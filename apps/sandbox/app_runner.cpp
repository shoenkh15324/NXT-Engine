#include "app_runner.hpp"

#include "benchmark_report.hpp"
#include "camera_setup.hpp"
#include "capture.hpp"
#include "scene.hpp"

#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <optional>
#include <string_view>

namespace nxt::sandbox {

namespace {

/// @brief 실행 종료 시점의 데이터셋 상태이다 (6-C1).
enum class DatasetOutcome : std::uint8_t {
    None,    ///< 데이터셋 요청이 없다.
    Ready,   ///< CpuReady이며 메타데이터를 기록했다.
    Failed,  ///< 구조적 오류로 실패했다.
    Pending, ///< 요청했지만 종료까지 완료되지 않았다.
};

/// @brief 데이터셋 결과를 상태별로 로그에 남기고 결과를 분류한다.
[[nodiscard]]
DatasetOutcome reportDatasetResult(const engine::Engine& engine, const Options& options,
                                   assets::dataset::DatasetId id) {
    if (!id.valid()) {
        return DatasetOutcome::None;
    }

    const assets::dataset::DatasetStatus status = engine.datasetStatus(id);
    const std::string path = status.sourcePath.empty() ? options.dataPath.string() : status.sourcePath;

    if (status.state == assets::dataset::DatasetState::Ready) {
        if (status.metadata.has_value()) {
            const assets::dataset::DatasetMetadata& metadata = *status.metadata;
            const std::string_view unit =
                metadata.unit.empty() ? std::string_view{"<none>"} : std::string_view{metadata.unit};
            NXT_LOG_INFO(Assets, Loaders,
                         "dataset metadata: path={} format={} dims={}x{}x{} scalar={} channels={} min={:.6g} "
                         "max={:.6g} spacing={:.6g},{:.6g},{:.6g} unit={} axes={} coordinateSystem={} transfer={} "
                         "fileBytes={} hash={:016x} state=ready progressKnown={} progress={:.3f} readBytes={} "
                         "uploadBytes={} id={} generation={} error=none errorCategory=none stage=none "
                         "messageKey=none recoverable=no totalBytes={} totalUploadBytes={}",
                         path, assets::dataset::toString(metadata.format), metadata.dims[0], metadata.dims[1],
                         metadata.dims[2], assets::dataset::toString(metadata.scalarType), metadata.channels,
                         metadata.valueMin, metadata.valueMax, metadata.voxelSpacing[0], metadata.voxelSpacing[1],
                         metadata.voxelSpacing[2], unit, assets::dataset::toString(metadata.axisOrder),
                         assets::dataset::toString(metadata.coordinateSystem), metadata.recommendedTransfer,
                         metadata.fileBytes, metadata.contentHash, status.progressKnown ? "yes" : "no",
                         status.progress, status.readBytes, status.uploadedBytes, status.id.value,
                         status.generation, status.totalBytes, status.totalUploadBytes);
        }
        return DatasetOutcome::Ready;
    }

    if ((status.state == assets::dataset::DatasetState::Failed) ||
        (status.state == assets::dataset::DatasetState::Cancelled)) {
        NXT_LOG_ERROR(Assets, Loaders,
                      "dataset failed: id={} path={} state={} error={} category={} stage={} messageKey={} "
                      "recoverable={} progressKnown={} progress={:.3f} readBytes={} uploadBytes={} generation={} "
                      "totalBytes={} totalUploadBytes={}",
                      id.value, path, assets::dataset::toString(status.state),
                      assets::dataset::toString(status.error.code),
                      assets::dataset::toString(assets::dataset::categoryOf(status.error.code)),
                      assets::dataset::toString(status.error.stage), status.error.messageKey(),
                      status.error.recoverable() ? "yes" : "no", status.progressKnown ? "yes" : "no",
                      status.progress, status.readBytes, status.uploadedBytes, status.generation,
                      status.totalBytes, status.totalUploadBytes);
        return DatasetOutcome::Failed;
    }

    NXT_LOG_WARN(Assets, Loaders,
                 "dataset still loading at exit: id={} path={} state={} error={} category={} stage={} messageKey={} "
                 "recoverable={} progressKnown={} progress={:.3f} readBytes={} uploadBytes={} generation={} "
                 "totalBytes={} totalUploadBytes={}",
                 id.value, path, assets::dataset::toString(status.state),
                 assets::dataset::toString(status.error.code),
                 assets::dataset::toString(assets::dataset::categoryOf(status.error.code)),
                 assets::dataset::toString(status.error.stage), status.error.messageKey(),
                 status.error.recoverable() ? "yes" : "no", status.progressKnown ? "yes" : "no", status.progress,
                 status.readBytes, status.uploadedBytes, status.generation, status.totalBytes,
                 status.totalUploadBytes);
    return DatasetOutcome::Pending;
}

} // namespace

std::string finishCapture(const RunContext& context) {
    const Options& options = context.options;
    const bool captureRequested = options.captureFrame.has_value() || !options.capturePath.empty() ||
                                  !options.captureJsonPath.empty() || options.frameHash;
    if (!captureRequested) {
        return {};
    }
    const auto captured = context.engine.takeCapturedFrame();
    if (!captured) {
        NXT_LOG_ERROR(Engine, None, "frame capture missing: frame={}", options.captureFrame.value_or(0));
        return {};
    }
    const std::string frameHash = std::format("{:016x}", app::hashCapturedFrame(*captured));
    NXT_LOG_INFO(Engine, None, "frame capture: hash={} size={}x{}", frameHash, captured->extent.width,
                 captured->extent.height);
    if (!options.capturePath.empty()) {
        (void)app::writeCapturedFramePpm(*captured, options.capturePath);
    }
    if (!options.captureJsonPath.empty()) {
        (void)app::writeCaptureInfoJson(options.captureJsonPath, options.features, context.fixtureHash, *captured);
    }
    return frameHash;
}

int runBenchmarkMode(const RunContext& context) {
    const Options& options = context.options;
    engine::Engine& engine = context.engine;

    int exitCode = 0;

    // 벤치마크 헤더는 측정 전에 적용된 설정을 그대로 남긴다. 이 줄과 결과 줄만
    // 있으면 나중에 같은 조건을 재현할 수 있다. workers는 자동(0)이 아니라 실제
    // 만들어진 수를 찍는다.
    const SceneKind sceneKind = context.sceneKind;
    const std::uint32_t objectCount = (sceneKind == SceneKind::Objects) ? options.objectCount : 0u;
    const std::uint32_t instanceCount = (sceneKind == SceneKind::Instances) ? options.instanceCount : 0u;
    const std::size_t meshCount = (sceneKind == SceneKind::Demo)    ? demoObjectCount(options.materialCount)
                                  : (sceneKind == SceneKind::Mesh) ? options.meshPaths.size()
                                  : (sceneKind == SceneKind::Instances) ? 1u
                                                                        : 0u;
    const std::size_t materialCount =
        (sceneKind == SceneKind::Demo) ? demoMaterialCount(options.materialCount) : 0u;
    {
        const std::string transitionAt =
            options.transitionSpecified ? std::to_string(options.transitionAt) : std::string{"none"};
        NXT_LOG_INFO(Engine, None,
                     "benchmark: settings scene={} objects={} instances={} meshes={} materials={} content={} "
                     "data={} dataPath={} frames={} warmup={} workers={} loadWorkers={} transitionAt={} motion={} "
                     "fov={:.1f} near={} far={} iblIrradianceSize={} iblPrefilterSize={} iblPrefilterMips={} "
                     "iblBrdfSize={} particles={} volumetric={} rayMarchSteps={} volumeSize={} features={} present={} "
                     "build={}",
                     sceneKindName(sceneKind), objectCount, instanceCount, meshCount, materialCount,
                     options.contentRoot.string(), options.features.data ? "on" : "off", options.dataPath.string(),
                     options.benchmarkFrames, options.benchmarkWarmup, engine.workerCount(),
                     options.loadWorkerCount, transitionAt, cameraMotionName(options.cameraMotion),
                     options.fovYRadians * kRadiansToDegrees, options.nearPlane, options.farPlane,
                     options.features.iblIrradianceSize, options.features.iblPrefilterSize,
                     options.features.iblPrefilterMipLevels, options.features.iblBrdfLutSize,
                     options.features.particleCount, options.features.volumetric ? "on" : "off",
                     options.features.rayMarchSteps, options.features.volumeSize,
                     engine::describeRenderFeatures(options.features), presentModeName(options.presentMode),
                     NXT_BUILD_TYPE);
    }

    // 3-A4: 측정 프레임마다 카메라 동작을 주입한다. 이동·회전·줌을 매 프레임
    // 적용해야 행렬 갱신 비용이 표본에 들어간다. 전환 주입과는 겹치지 않는다.
    // 주입 자체(카메라 변경 함수 호출)는 프레임 표본 밖에서 일어나므로 여기서
    // 따로 합산해 평균 비용을 남긴다.
    std::uint64_t cameraMotionNs = 0;
    std::uint64_t cameraMotionCalls = 0;
    std::function<void(std::size_t)> onMeasuredFrame;
    if (options.transitionSpecified) {
        // 2-D: 측정 K번째 프레임 뒤에 현재 씬을 내리고 같은 콘텐츠를 다시 요청한다.
        // 전환 자체와 이후 로딩·업로드가 측정 표본에 들어간다.
        onMeasuredFrame = [&context](std::size_t measuredFrame) {
            const Options& transitionOptions = context.options;
            if (measuredFrame != transitionOptions.transitionAt) {
                return;
            }

            const std::uint32_t generation = context.engine.switchScene();
            const bool rebuilt = buildSceneWorld(context.engine, transitionOptions, context.sceneKind,
                                                 assets::AssetOwnership::Scene);

            NXT_LOG_INFO(Engine, None, "benchmark: transition injected measuredFrame={} generation={} rebuilt={}",
                         measuredFrame, generation, rebuilt ? "yes" : "no");
        };
    } else if (options.cameraMotion != CameraMotion::None) {
        onMeasuredFrame = [&context, &cameraMotionNs, &cameraMotionCalls](std::size_t measuredFrame) {
            const auto start = std::chrono::steady_clock::now();
            applyCameraMotion(context.engine.camera(), context.options.cameraMotion, measuredFrame);
            const auto elapsed = std::chrono::steady_clock::now() - start;
            cameraMotionNs +=
                static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
            ++cameraMotionCalls;
        };
    }

    const engine::BenchmarkResult result =
        engine.runBenchmark(options.benchmarkWarmup, options.benchmarkFrames, onMeasuredFrame);
    const std::string frameHash = finishCapture(context);
    const DatasetOutcome datasetOutcome = reportDatasetResult(engine, options, context.dataset);

    const bool captureRequested = options.captureFrame.has_value() || !options.capturePath.empty() ||
                                  !options.captureJsonPath.empty() || options.frameHash;
    // 3-D2: 창 닫힘·자산 실패·캡처 누락은 성공으로 보고하지 않는다.
    const bool datasetIncomplete =
        (datasetOutcome == DatasetOutcome::Failed) || (datasetOutcome == DatasetOutcome::Pending);
    if (benchmarkFailed(result) || (captureRequested && frameHash.empty()) || datasetIncomplete) {
        exitCode = 1;
    }
    if (!options.reportPath.empty() &&
        !writeBenchmarkReportJson(options.reportPath, options, result,
                                  BenchmarkReportInfo{.fixtureHash = context.fixtureHash,
                                                      .frameHash = frameHash,
                                                      .actualWorkers = engine.workerCount(),
                                                      .meshCount = meshCount,
                                                      .materialCount = materialCount,
                                                      .deviceFeatures = engine.deviceFeatures()},
                                  engine.camera())) {
        NXT_LOG_ERROR(Engine, None, "benchmark report write failed: {}", options.reportPath.string());
        exitCode = 1;
    }

    if (cameraMotionCalls > 0) {
        const double averageUs =
            static_cast<double>(cameraMotionNs) / static_cast<double>(cameraMotionCalls) / 1000.0;
        NXT_LOG_INFO(Renderer, None, "camera motion cost: calls={} avg={:.3f}us", cameraMotionCalls, averageUs);
    }

    return exitCode;
}

int runInteractiveMode(const RunContext& context) {
    context.engine.run();
    const std::string frameHash = finishCapture(context);
    const DatasetOutcome datasetOutcome = reportDatasetResult(context.engine, context.options, context.dataset);

    const Options& options = context.options;
    const bool captureRequested = options.captureFrame.has_value() || !options.capturePath.empty() ||
                                  !options.captureJsonPath.empty() || options.frameHash;
    const bool datasetIncomplete =
        (datasetOutcome == DatasetOutcome::Failed) || (datasetOutcome == DatasetOutcome::Pending);
    return ((captureRequested && frameHash.empty()) || datasetIncomplete) ? 1 : 0;
}

} // namespace nxt::sandbox
