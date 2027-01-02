#include "stress.hpp"

#include "scene.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/math/mat4.hpp>

namespace nxt::sandbox {

namespace {

namespace assets = ::nxt::assets;
namespace eng = ::nxt::engine;
namespace math = ::nxt::math;

/**
 * @brief 전환 뒤 지연 파괴가 끝날 때까지 진행하는 프레임 수이다.
 *
 * swapchain 레인 수(2~4)보다 넉넉해야 마지막 사용 레인의 fence가 신호되고
 * ResourceDeletion::collect()가 자원을 실제로 파괴한다.
 */
constexpr std::uint32_t kDrainFrames = 5;

/// @brief App 소유 공유 텍스처가 GPU에 게시되기를 기다리는 최대 프레임 수이다.
constexpr std::uint32_t kSharedWarmupFrames = 120;

/// @brief 종료 주입을 시점별로 반복하는 횟수이다.
constexpr std::uint32_t kShutdownRepeats = 2;

/// @brief 프레임 수명 stress의 워밍업 프레임 수이다.
constexpr std::uint32_t kFrameLifetimeWarmupFrames = 8;

/// @brief 프레임 수명 stress의 측정 프레임 수이다.
constexpr std::uint32_t kFrameLifetimeFrames = 300;

/// @brief 프레임 수명 stress 월드의 인스턴스 수이다.
constexpr std::uint32_t kFrameLifetimeInstances = 64;

/// @brief 데이터셋이 Ready 될 때까지 기다리는 최대 프레임 수이다 (6-C4).
constexpr std::uint32_t kDatasetReadyMaxFrames = 300;

/// @brief 나노초를 밀리초 실수로 바꾼다.
constexpr double nsToMs(std::uint64_t nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / 1.0e6;
}

[[nodiscard]]
math::Mat4 placementTransform(std::uint32_t index) noexcept {
    const float x = -1.8f + (0.6f * static_cast<float>(index % 6u));
    return math::translation(math::Vec3{x, 0.0f, -3.0f}) * math::scale(0.5f);
}

/**
 * @brief 정상 씬이다. 텍스처 하나와 메시 둘을 Scene 소유로 요청한다.
 */
void requestNormalScene(eng::Engine& engine, std::uint32_t index) {
    const assets::TextureHandle texture =
        engine.requestTexture("texture/uv_quad.gltf", assets::AssetOwnership::Scene);

    (void)engine.requestMesh("texture/uv_quad.gltf",
                             eng::SceneObject{
                                 .transform = placementTransform(index),
                                 .color = {1.0f, 1.0f, 1.0f},
                                 .texture = texture,
                                 .space = eng::SceneSpace::World,
                             },
                             assets::AssetOwnership::Scene);

    (void)engine.requestMesh("gltf/triangle_indexed.gltf",
                             eng::SceneObject{
                                 .transform = placementTransform(index + 3u),
                                 .color = {0.35f, 0.85f, 1.0f},
                                 .space = eng::SceneSpace::World,
                             },
                             assets::AssetOwnership::Scene);
}

/**
 * @brief 손상 씬이다. 모든 요청이 비동기 실패로 끝나고 기존 씬은 유지된다.
 */
void requestCorruptScene(eng::Engine& engine, std::uint32_t index) {
    (void)engine.requestTexture("texture/corrupt_png.gltf", assets::AssetOwnership::Scene);
    (void)engine.requestMesh("gltf/corrupt_json.gltf",
                             eng::SceneObject{
                                 .transform = placementTransform(index),
                                 .space = eng::SceneSpace::World,
                             },
                             assets::AssetOwnership::Scene);
    (void)engine.requestMesh("gltf/corrupt_container.glb",
                             eng::SceneObject{
                                 .transform = placementTransform(index + 3u),
                                 .space = eng::SceneSpace::World,
                             },
                             assets::AssetOwnership::Scene);
}

[[nodiscard]]
bool sameResources(const eng::ResourceSnapshot& lhs, const eng::ResourceSnapshot& rhs) noexcept {
    return (lhs.liveMeshRequests == rhs.liveMeshRequests) && (lhs.cpuReadyMeshes == rhs.cpuReadyMeshes) &&
           (lhs.meshCpuBytes == rhs.meshCpuBytes) && (lhs.liveTextureRequests == rhs.liveTextureRequests) &&
           (lhs.cpuReadyTextures == rhs.cpuReadyTextures) && (lhs.textureCpuBytes == rhs.textureCpuBytes) &&
           (lhs.liveDatasetRequests == rhs.liveDatasetRequests) && (lhs.cpuReadyDatasets == rhs.cpuReadyDatasets) &&
           (lhs.datasetCpuBytes == rhs.datasetCpuBytes) && (lhs.gpuMeshes == rhs.gpuMeshes) &&
           (lhs.gpuMeshBytes == rhs.gpuMeshBytes) && (lhs.gpuTextures == rhs.gpuTextures) &&
           (lhs.reservedGpuTextures == rhs.reservedGpuTextures) && (lhs.gpuTextureBytes == rhs.gpuTextureBytes) &&
           (lhs.sceneObjects == rhs.sceneObjects) && (lhs.worldObjects == rhs.worldObjects);
}

void logSnapshot(const char* label, const eng::ResourceSnapshot& snapshot) {
    NXT_LOG_INFO(Engine, None,
                 "stress: {} cpu(mesh={}/{}/{}B texture={}/{}/{}B) gpu(mesh={}/{}B texture={}/{}res/{}B) "
                 "objects(scene={} world={})",
                 label, snapshot.liveMeshRequests, snapshot.cpuReadyMeshes, snapshot.meshCpuBytes,
                 snapshot.liveTextureRequests, snapshot.cpuReadyTextures, snapshot.textureCpuBytes,
                 snapshot.gpuMeshes, snapshot.gpuMeshBytes, snapshot.gpuTextures, snapshot.reservedGpuTextures,
                 snapshot.gpuTextureBytes, snapshot.sceneObjects, snapshot.worldObjects);
}

[[nodiscard]]
bool sameFrameResources(const eng::ResourceSnapshot& lhs, const eng::ResourceSnapshot& rhs) noexcept {
    return (lhs.liveMeshRequests == rhs.liveMeshRequests) && (lhs.cpuReadyMeshes == rhs.cpuReadyMeshes) &&
           (lhs.meshCpuBytes == rhs.meshCpuBytes) && (lhs.liveTextureRequests == rhs.liveTextureRequests) &&
           (lhs.cpuReadyTextures == rhs.cpuReadyTextures) && (lhs.textureCpuBytes == rhs.textureCpuBytes) &&
           (lhs.liveDatasetRequests == rhs.liveDatasetRequests) && (lhs.cpuReadyDatasets == rhs.cpuReadyDatasets) &&
           (lhs.datasetCpuBytes == rhs.datasetCpuBytes) && (lhs.gpuMeshes == rhs.gpuMeshes) &&
           (lhs.gpuMeshBytes == rhs.gpuMeshBytes) && (lhs.gpuTextures == rhs.gpuTextures) &&
           (lhs.reservedGpuTextures == rhs.reservedGpuTextures) && (lhs.gpuTextureBytes == rhs.gpuTextureBytes) &&
           (lhs.sceneObjects == rhs.sceneObjects) && (lhs.worldObjects == rhs.worldObjects) &&
           (lhs.transientBytes == rhs.transientBytes) &&
           (lhs.descriptorUpdates == rhs.descriptorUpdates) && (lhs.pipelineCount == rhs.pipelineCount) &&
           (lhs.pipelineCreations == rhs.pipelineCreations) && (lhs.shadowResolution == rhs.shadowResolution) &&
           (lhs.shadowMemoryBytes == rhs.shadowMemoryBytes) && (lhs.instanceBufferCount == rhs.instanceBufferCount) &&
           (lhs.instanceBufferBytes == rhs.instanceBufferBytes) &&
           (lhs.instanceAllocationCount == rhs.instanceAllocationCount) &&
           (lhs.indirectBufferCount == rhs.indirectBufferCount) &&
           (lhs.indirectBufferBytes == rhs.indirectBufferBytes) &&
           (lhs.indirectAllocationCount == rhs.indirectAllocationCount) &&
           (lhs.bindlessAllocations == rhs.bindlessAllocations) &&
           (lhs.bindlessReallocations == rhs.bindlessReallocations) &&
           (lhs.bindlessMemoryBytes == rhs.bindlessMemoryBytes) &&
           (lhs.iblMemoryBytes == rhs.iblMemoryBytes) && (lhs.postprocessMemoryBytes == rhs.postprocessMemoryBytes) &&
           (lhs.particleMemoryBytes == rhs.particleMemoryBytes) && (lhs.volumeMemoryBytes == rhs.volumeMemoryBytes);
}

void logFrameSnapshot(const char* label, const eng::ResourceSnapshot& snapshot) {
    NXT_LOG_INFO(Engine, None,
                 "stress: {} render(transient={}B descriptors={} pipelines={} creates={} shadow={}px={}B "
                 "instances(buffers={} bytes={} allocations={}) indirect(buffers={} bytes={} allocations={}) "
                 "bindless(allocations={} reallocations={} memory={}B) ibl={}B postprocess={}B particles={}B volume={}B)",
                 label, snapshot.transientBytes, snapshot.descriptorUpdates, snapshot.pipelineCount,
                 snapshot.pipelineCreations, snapshot.shadowResolution, snapshot.shadowMemoryBytes,
                 snapshot.instanceBufferCount, snapshot.instanceBufferBytes, snapshot.instanceAllocationCount,
                 snapshot.indirectBufferCount, snapshot.indirectBufferBytes, snapshot.indirectAllocationCount,
                 snapshot.bindlessAllocations, snapshot.bindlessReallocations, snapshot.bindlessMemoryBytes,
                 snapshot.iblMemoryBytes, snapshot.postprocessMemoryBytes, snapshot.particleMemoryBytes,
                 snapshot.volumeMemoryBytes);
}

const char* phaseName(int phase) noexcept {
    switch (phase) {
        case 0:
            return "loading";
        case 1:
            return "upload";
        default:
            return "transition";
    }
}

} // namespace

bool runTransitionStress(eng::Engine& engine, const Options& options) {
    TransitionStressSummary summary;

    // App 소유 공유 텍스처를 요청하고 곧바로 전환한다. 완료가 늦게 도착해도
    // 공유 자산은 stale로 폐기되지 않고 새 씬에서도 쓸 수 있어야 한다 (2-C5).
    const assets::TextureHandle shared = engine.requestTexture("texture/uv_quad.gltf", assets::AssetOwnership::App);
    if (!shared.valid()) {
        NXT_LOG_ERROR(Engine, None, "stress: shared app texture request rejected");
        return false;
    }

    (void)engine.switchScene();

    bool sharedReady = false;
    for (std::uint32_t frame = 0; frame < kSharedWarmupFrames; ++frame) {
        engine.runFrames(1);
        if (engine.resourceSnapshot().gpuTextures >= 2) {
            sharedReady = true;
            break;
        }
    }

    if (!sharedReady) {
        NXT_LOG_ERROR(Engine, None, "stress: shared app texture was lost across scene switch");
        return false;
    }

    const eng::ResourceSnapshot baseline = engine.resourceSnapshot();
    logSnapshot("baseline", baseline);

    for (std::uint32_t index = 0; index < options.stressTransitions; ++index) {
        // 이전 씬을 내리고 지연 파괴가 끝날 때까지 프레임을 진행한다.
        (void)engine.switchScene();
        engine.runFrames(kDrainFrames);

        const eng::ResourceSnapshot idle = engine.resourceSnapshot();
        if (!sameResources(idle, baseline)) {
            logSnapshot("idle", idle);
            logSnapshot("expected", baseline);
            NXT_LOG_ERROR(Engine, None, "stress: resources did not return to baseline after transition {}", index);
            return false;
        }

        const bool corrupt = (index % 4u) == 3u;
        const bool interrupted = (index % 7u) == 5u;

        if (corrupt) {
            requestCorruptScene(engine, index);
            ++summary.corruptScenes;
        } else {
            requestNormalScene(engine, index);
        }

        ++summary.transitions;
        if (interrupted) {
            // 로딩·업로드가 끝나기 전에 다음 루프의 switchScene()을 주입한다.
            ++summary.interruptedTransitions;
        } else {
            engine.runFrames(kDrainFrames);
        }
    }

    // 마지막 씬을 내리고 남은 지연 파괴를 수거한 뒤 기준선과 비교한다.
    (void)engine.switchScene();
    engine.runFrames(kDrainFrames);

    const eng::ResourceSnapshot finalSnapshot = engine.resourceSnapshot();
    if (!sameResources(finalSnapshot, baseline)) {
        logSnapshot("final", finalSnapshot);
        logSnapshot("expected", baseline);
        NXT_LOG_ERROR(Engine, None, "stress: resources did not return to baseline after final unload");
        return false;
    }

    NXT_LOG_INFO(Engine, None,
                 "stress: transitions={} corrupt={} interrupted={} baselineRestored=true",
                 summary.transitions, summary.corruptScenes, summary.interruptedTransitions);
    return true;
}

bool runFrameLifetimeStress(eng::Engine& engine, const Options& options) {
    if (!buildInstancedWorld(engine, kFrameLifetimeInstances)) {
        NXT_LOG_ERROR(Engine, None, "stress: failed to build frame-lifetime world");
        return false;
    }

    if (engine.runFrames(kFrameLifetimeWarmupFrames) != kFrameLifetimeWarmupFrames) {
        NXT_LOG_ERROR(Engine, None, "stress: frame-lifetime warmup interrupted");
        return false;
    }

    const eng::ResourceSnapshot baseline = engine.resourceSnapshot();
    logFrameSnapshot("frame-baseline", baseline);

    std::uint32_t datasetLoadingFrames = 0;
    std::uint64_t datasetMaxFrameNs = 0;
    if (options.features.data) {
        const assets::dataset::DatasetId datasetId = engine.requestDataset(options.dataPath.string());
        if (!datasetId.valid()) {
            NXT_LOG_ERROR(Engine, None, "stress: dataset request rejected path={}", options.dataPath.string());
            return false;
        }
        NXT_LOG_INFO(Engine, None, "stress: dataset request id={} path={} requestLatency={:.3f}ms", datasetId.value,
                     options.dataPath.string(), nsToMs(engine.lastDatasetTiming().requestLatencyNs));

        bool datasetReady = false;
        while (datasetLoadingFrames < kDatasetReadyMaxFrames) {
            const auto frameStart = std::chrono::steady_clock::now();
            if (engine.runFrames(1) != 1) {
                NXT_LOG_ERROR(Engine, None, "stress: dataset loading frame interrupted: frame={}",
                              datasetLoadingFrames);
                return false;
            }
            const auto frameElapsed = std::chrono::steady_clock::now() - frameStart;
            const std::uint64_t frameNs =
                static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(frameElapsed).count());
            datasetMaxFrameNs = std::max(datasetMaxFrameNs, frameNs);
            ++datasetLoadingFrames;

            const assets::dataset::DatasetStatus status = engine.datasetStatus(datasetId);
            if ((status.state == assets::dataset::DatasetState::Failed) ||
                (status.state == assets::dataset::DatasetState::Cancelled)) {
                NXT_LOG_ERROR(Engine, None,
                              "stress: dataset failed during loading state={} error={} errorCategory={} stage={} "
                              "messageKey={} recoverable={} progressKnown={} progress={:.3f} readBytes={} "
                              "uploadBytes={}",
                              assets::dataset::toString(status.state),
                              assets::dataset::toString(status.error.code),
                              assets::dataset::toString(assets::dataset::categoryOf(status.error.code)),
                              assets::dataset::toString(status.error.stage), status.error.messageKey(),
                              status.error.recoverable() ? "yes" : "no", status.progressKnown ? "yes" : "no",
                              status.progress, status.readBytes, status.uploadedBytes);
                return false;
            }
            if (status.state == assets::dataset::DatasetState::Ready) {
                datasetReady = true;
                break;
            }
        }
        if (!datasetReady) {
            NXT_LOG_ERROR(Engine, None, "stress: dataset not ready within {} frames", kDatasetReadyMaxFrames);
            return false;
        }

        const eng::AssetLoader::DatasetTiming& timing = engine.lastDatasetTiming();
        const eng::ResourceSnapshot readySnapshot = engine.resourceSnapshot();
        const assets::dataset::DatasetStatus readyStatus = engine.datasetStatus(datasetId);
        NXT_LOG_INFO(Engine, None,
                     "stress: dataset ready loadingFrames={} requestLatency={:.3f}ms ready={:.3f}ms upload={:.3f}ms "
                     "uploadCpu={:.3f}ms uploadGpu={:.3f}ms uploadFrames={} maxLoadingFrame={:.3f}ms "
                     "datasetCpuBytes={} volumeBytes={} state={} error={} errorCategory={} progressKnown={} "
                     "progress={:.3f} readBytes={} uploadBytes={}",
                     datasetLoadingFrames, nsToMs(timing.requestLatencyNs), nsToMs(timing.requestToReadyNs),
                     nsToMs(timing.uploadNs), nsToMs(timing.uploadCpuNs), nsToMs(timing.uploadGpuNs),
                     timing.uploadFrames, nsToMs(datasetMaxFrameNs), readySnapshot.datasetCpuBytes,
                     readySnapshot.volumeMemoryBytes, assets::dataset::toString(readyStatus.state),
                     assets::dataset::toString(readyStatus.error.code),
                     assets::dataset::toString(assets::dataset::categoryOf(readyStatus.error.code)),
                     readyStatus.progressKnown ? "yes" : "no", readyStatus.progress, readyStatus.readBytes,
                     readyStatus.uploadedBytes);
        if (!sameFrameResources(readySnapshot, baseline)) {
            logFrameSnapshot("frame-ready", readySnapshot);
            logFrameSnapshot("frame-expected", baseline);
            NXT_LOG_ERROR(Engine, None, "stress: resources did not return to baseline after dataset ready");
            return false;
        }
    }

    for (std::uint32_t frame = 0; frame < kFrameLifetimeFrames; ++frame) {
        if (engine.runFrames(1) != 1) {
            NXT_LOG_ERROR(Engine, None, "stress: frame-lifetime frame interrupted: frame={}", frame);
            return false;
        }

        const eng::ResourceSnapshot snapshot = engine.resourceSnapshot();
        if (snapshot.pipelineCreations != 0) {
            NXT_LOG_ERROR(Engine, None, "stress: pipeline created during frame-lifetime frame={}", frame);
            logFrameSnapshot("frame-current", snapshot);
            return false;
        }
        if (!sameFrameResources(snapshot, baseline)) {
            NXT_LOG_ERROR(Engine, None, "stress: frame resources drifted at frame={}", frame);
            logFrameSnapshot("frame-current", snapshot);
            logFrameSnapshot("frame-expected", baseline);
            return false;
        }
    }

    if (options.features.data) {
        NXT_LOG_INFO(Engine, None,
                     "stress: frame-lifetime warmup={} frames={} datasetLoadingFrames={} pipelineCreations=0 "
                     "baselineRestored=true",
                     kFrameLifetimeWarmupFrames, kFrameLifetimeFrames, datasetLoadingFrames);
    } else {
        NXT_LOG_INFO(Engine, None,
                     "stress: frame-lifetime warmup={} frames={} pipelineCreations=0 baselineRestored=true",
                     kFrameLifetimeWarmupFrames, kFrameLifetimeFrames);
    }
    return true;
}

bool runShutdownStress(const eng::EngineDesc& desc) {
    for (std::uint32_t repeat = 0; repeat < kShutdownRepeats; ++repeat) {
        for (int phase = 0; phase < 3; ++phase) {
            auto engine = eng::Engine::create(desc);
            if (!engine) {
                NXT_LOG_ERROR(Engine, None, "stress: engine creation failed for shutdown phase={}", phaseName(phase));
                return false;
            }

            requestNormalScene(*engine, repeat);

            // 단계별로 정리가 시작되는 지점을 옮긴다. 소멸자가 shutdown()을 불러
            // 로딩 worker 정지·예약 GPU 슬롯 해제·CPU 요청 해제를 수행한다.
            if (phase == 1) {
                engine->runFrames(1);
            } else if (phase == 2) {
                engine->runFrames(3);
                (void)engine->switchScene();
            }

            const eng::ResourceSnapshot snapshot = engine->resourceSnapshot();
            NXT_LOG_INFO(Engine, None,
                         "stress: shutdown injected phase={} repeat={} liveCpu(mesh={} texture={}) liveGpu(mesh={} "
                         "texture={})",
                         phaseName(phase), repeat, snapshot.liveMeshRequests, snapshot.liveTextureRequests,
                         snapshot.gpuMeshes, snapshot.gpuTextures);
        }
    }

    return true;
}

} // namespace nxt::sandbox
