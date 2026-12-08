#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/scene/scene_proxy_bridge.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>

namespace nxt::engine {

namespace {

/// @brief 프레임 요약을 로그로 남기는 주기(밀리초)이다.
constexpr std::uint64_t kReportIntervalMs = 1000;

/**
 * @brief 이벤트 큐가 보관할 수 있는 최대 이벤트 수이다.
 *
 * 한 프레임에 worker가 낼 수 있는 이벤트보다 넉넉하게 잡는다. 넘치면 publish()가
 * false를 돌려주고 dropped로 집계된다.
 */
constexpr std::size_t kEventQueueCapacity = 1024;

/**
 * @brief 프레임 요약을 로그로 남기는 주기(밀리초)이다.
 *
 * 컬링 한 배치는 worker마다 kChunksPerWorker(4)개를 넘지 않는다. 여유를 두어
 * 앞으로 잡 종류가 늘어도 제출이 큐 대기로 멈추지 않게 한다.
 */
constexpr std::size_t kJobQueueCapacity = 64;

/// @brief GPU 업로드를 기다리는 메시 요청의 상한이다.
constexpr std::size_t kMaxPendingMeshes = 16;

/// @brief GPU 업로드를 기다리는 텍스처 요청의 상한이다.
constexpr std::size_t kMaxPendingTextures = 16;

/// @brief 나노초를 밀리초 실수로 바꾼다. 지연 로그에 쓴다.
constexpr double nsToMs(std::uint64_t ns) noexcept {
    return static_cast<double>(ns) / 1.0e6;
}

/**
 * @brief EngineDesc의 worker 수를 실제 worker 수로 바꾼다.
 *
 * 0은 "자동"이다. hardware_concurrency()가 0을 돌려주는 환경은
 * defaultWorkerCount()가 1로 보정한다.
 *
 * @param[in] requested EngineDesc에 적힌 값.
 * @return 1 이상의 worker 수.
 */
[[nodiscard]]
std::size_t resolveWorkerCount(std::size_t requested) noexcept {
    return (requested == 0) ? jobs::defaultWorkerCount() : requested;
}

/**
 * @brief glTF의 column-major 16개 float를 Mat4로 옮긴다.
 */
[[nodiscard]]
math::Mat4 columnMajorMat4(const std::array<float, 16>& elements) noexcept {
    math::Mat4 matrix;
    for (std::uint32_t row = 0; row < 4; ++row) {
        for (std::uint32_t column = 0; column < 4; ++column) {
            matrix(row, column) = elements[(column * 4u) + row];
        }
    }
    return matrix;
}

/// @brief CpuBounds를 math::Aabb로 옮긴다.
[[nodiscard]]
math::Aabb cpuBoundsToAabb(const assets::CpuBounds& bounds) noexcept {
    return {
        .min = {bounds.min[0], bounds.min[1], bounds.min[2]},
        .max = {bounds.max[0], bounds.max[1], bounds.max[2]},
    };
}

/// @brief EngineDesc에서 로딩 설정을 만든다.
[[nodiscard]]
assets::AsyncLoadConfig makeLoadConfig(const EngineDesc& desc) {
    assets::AsyncLoadConfig config;
    config.contentRoot = desc.contentRoot;
    config.workerCount = (desc.loadWorkerCount == 0) ? 1 : desc.loadWorkerCount;
    return config;
}

} // namespace

std::unique_ptr<Engine> Engine::create(const EngineDesc& desc) {
    auto window = platform::window::createWindow(desc.window);
    if (!window) {
        NXT_LOG_ERROR(Engine, None, "window creation failed: {}", desc.window.title);
        return nullptr;
    }

    NXT_LOG_INFO(Platform, Window, "window ready : {}x{} \"{}\"", window->width(), window->height(), desc.window.title);

    return std::unique_ptr<Engine>{new Engine(desc, std::move(window))};
}

Engine::Engine(const EngineDesc& desc, std::unique_ptr<platform::window::Window> window)
    : window_(std::move(window)),
      scheduler_(resolveWorkerCount(desc.workerCount), kJobQueueCapacity),
      eventQueue_(kEventQueueCapacity) {
    // surface는 창의 핸들을 참조하므로 창을 만든 뒤에 만든다. device와 swapchain은
    // surface를 거쳐 창에 묶인다.
    instance_ = rhi::Instance::create(rhi::InstanceDesc{.appName = desc.appName});
    surface_ = instance_->createSurface(window_->native());
    device_ = instance_->createDevice(rhi::DeviceDesc{.surface = surface_});
    swapchain_ = rhi::Swapchain::create(
        *device_, rhi::SwapchainDesc{.surface = surface_,
                                     .presentMode = desc.presentMode,
                                     .extent = rhi::Extent2D{window_->width(), window_->height()}});

    // 컬링은 첫 프레임부터 병렬로 돈다. worker를 미리 세워 두어 프레임 중간에
    // 스레드를 만들지 않는다. 스레드 생성 실패는 복구하지 않는다 (ThreadSource 계약)
    scheduler_.start(threadSource_);
    NXT_LOG_INFO(Engine, Jobs, "worker pool ready: workers={}", scheduler_.workerCount());

    // 로딩은 프레임 Scheduler와 분리한다. 긴 파싱이 cull()의 waitIdle()을
    // 막지 않게 하기 위해서다(phase2.md §2).
    assetLoader_ = std::make_unique<assets::AsyncAssetLoader>(assetManager_, makeLoadConfig(desc));
    assetLoader_->start();
    NXT_LOG_INFO(Assets, Loaders, "load worker pool ready: workers={}", assetLoader_->workerCount());

    // 파이프라인이 두 부착물의 형식을 알아야 하므로 swapchain 뒤에 만든다. 깊이 형식은
    // 프레임 루프가 이미지를 만들 때 쓰는 값과 같아야 한다. 렌더러는 컬링을 스케줄러에
    // 맡기므로 스케줄러보다 먼저 파괴되어야 한다 (멤버 선언 순서).
    renderer_ = std::make_unique<renderer::Renderer>(*device_, scheduler_, swapchain_->format(),
                                                     FrameLoop::kDepthFormat, desc.vertexShader, desc.fragmentShader);

    // 프레임 루프는 렌더러와 월드를 참조로 잡는다. 둘 다 프레임 루프보다 오래
    // 살아야 하므로 멤버 선언 순서도 그에 맞춘다.
    renderer::Renderer* sceneRenderer = renderer_.get();
    renderer::World* sceneWorld = &world_;
    renderer::DrawList* sceneDrawList = &drawList_;
    renderer::Camera* sceneCamera = &camera_;
    const bool culling = desc.culling;

    frameLoop_ = FrameLoop::create(*device_, *swapchain_,
                                   [sceneRenderer, sceneWorld, sceneDrawList, sceneCamera,
                                    culling](rhi::CommandEncoder& encoder, const FrameTarget& target) {
                                       const float width = static_cast<float>(target.extent.width);
                                       const float height = static_cast<float>(target.extent.height);
                                       const float aspect = (height > 0.0f) ? (width / height) : 1.0f;

                                       const math::Mat4 viewProjection = sceneCamera->viewProjection(aspect);
                                       const math::Frustum cameraFrustum = sceneCamera->frustum(aspect);

                                       {
                                           NXT_PROFILE_SCOPE("cull");
                                           sceneRenderer->cull(*sceneWorld, cameraFrustum, culling, *sceneDrawList);
                                       }
                                       return sceneRenderer->record(encoder,
                                                                    renderer::FrameContext{
                                                                        .color = target.color,
                                                                        .colorFormat = target.colorFormat,
                                                                        .depth = target.depth,
                                                                        .depthFormat = target.depthFormat,
                                                                        .extent = target.extent,
                                                                        .viewProjection = viewProjection,
                                                                        .drawList = sceneDrawList->objects(),
                                                                    },
                                                                    *sceneWorld);
                                   });

    frameLoop_->setProfilerEnabled(desc.profiler);
    NXT_LOG_INFO(Engine, None, "profiler: enabled={}", desc.profiler ? "on" : "off");
}

Engine::~Engine() {
    // 로딩 worker를 먼저 멈춘다. join()은 남은 결과와 이벤트를 버리므로
    // 이후에는 AssetManager·이벤트 큐를 만지지 않는다.
    if (assetLoader_) {
        assetLoader_->stop();
        assetLoader_->join();
    }

    // GPU 예약만 잡힌 텍스처를 먼저 정리한다. renderer_가 살아 있을 때 파괴해야 한다.
    if (!pendingTextures_.empty()) {
        NXT_LOG_INFO(Assets, Loaders, "shutdown: unloading pending textures={}", pendingTextures_.size());
        for (const PendingTexture& pending : pendingTextures_) {
            renderer_->destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
        }
        pendingTextures_.clear();
    }

    // 아직 GPU 게시 전인 메시 요청을 해제한다.
    if (!pendingMeshes_.empty()) {
        NXT_LOG_INFO(Assets, Loaders, "shutdown: unloading pending meshes={}", pendingMeshes_.size());
        for (const PendingMesh& pending : pendingMeshes_) {
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
        }
        pendingMeshes_.clear();
    }

    // 종료 시 결과 소유자가 남지 않았음을 로그와 assert로 확인한다.
    const assets::AssetManagerStats assetStats = assetManager_.stats();
    NXT_ASSERT(assetStats.liveRequests == 0);
    NXT_ASSERT(assetStats.cpuReady == 0);
    NXT_ASSERT(assetStats.cpuBytes == 0);
    NXT_ASSERT(assetStats.liveTextureRequests == 0);
    NXT_ASSERT(assetStats.cpuImages == 0);
    NXT_ASSERT(assetStats.cpuImageBytes == 0);
    NXT_LOG_INFO(Assets, Loaders,
                 "assets shutdown: meshLive={} meshCpuReady={} meshBytes={} textureLive={} textureCpuReady={} "
                 "textureBytes={}",
                 assetStats.liveRequests, assetStats.cpuReady, assetStats.cpuBytes, assetStats.liveTextureRequests,
                 assetStats.cpuImages, assetStats.cpuImageBytes);

    frameLoop_.reset();
    scheduler_.stop();
    scheduler_.join();
    renderer_.reset();
    swapchain_.reset();
    device_.reset();
    instance_->destroySurface(surface_);
    instance_.reset();
    window_.reset();
}

void Engine::run() {
    core::time::Timer reportTimer;

    while (pumpFrame() != PumpResult::WindowClosed) {
        if (reportTimer.elapsedMs() < kReportIntervalMs) {
            continue;
        }
        logFrameSummary();
        reportTimer.reset();
    }
    // 1초보다 짧게 끝나도 숫자를 남긴다. 닫자마다 결과를 볼 수 있어야 한다.
    logFrameSummary();
    NXT_LOG_INFO(Platform, Window, "window closed");
}

void Engine::runBenchmark(std::size_t warmupFrames, std::size_t frames) {
    // warmup 값을 적용하고 이전 표본을 버린다. run()과 달리 중간 요약을 찍지 않아
    // 로그 I/O가 측정 구간에 섞이지 않는다.
    frameLoop_->resetStats(warmupFrames);

    const std::size_t totalFrames = warmupFrames + frames;
    core::time::Timestamp measureStart = core::time::now();
    std::size_t presented = 0;
    bool windowClosed = false;

    while (presented < totalFrames) {
        const PumpResult result = pumpFrame();
        if (result == PumpResult::WindowClosed) {
            windowClosed = true;
            break;
        }
        if (result != PumpResult::Presented) {
            // 최소화 · out-of-date는 제시된 프레임이 아니다. 세지 않고 다음을 기다린다.
            continue;
        }

        ++presented;
        if (presented == warmupFrames) {
            // 워밍업이 끝난 시점부터 벽시계 시간을 잰다. fps는 이 구간의 실제
            // 프레임률이므로 FIFO에서는 주사율 상한이 그대로 드러난다.
            measureStart = core::time::now();
        }
    }
    const core::time::Timestamp measureEnd = core::time::now();

    // 마지막 레인 수만큼의 표본은 fence 신호를 기다려야 통계에 들어간다. 여기서
    // 비우지 않으면 리포트가 마지막 2~3프레임을 빠뜨린다.
    frameLoop_->flushStats();
    const FrameSummary summary = frameLoop_->stats().summary();

    const double wallSeconds = static_cast<double>((measureEnd - measureStart).ns()) / 1.0e9;
    const double fps = (wallSeconds > 0.0) ? static_cast<double>(summary.frames) / wallSeconds : 0.0;
    const double fpsUpper = (summary.cpuFrameMs > 0.0) ? (1000.0 / summary.cpuFrameMs) : 0.0;
    const double objectsPerSecond = fps * static_cast<double>(world_.objectCount());

    // 리포트 필드는 phase1-profiler-overhead.md §6을 따른다. 설정은 앱이 실행 전에
    // `benchmark: settings` 줄로 남기고, 여기서는 측정 결과만 남긴다.
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: result status={} frames={} warmup={} wall={:.3f}s fps={:.1f} fps*={:.1f} "
                 "throughput={:.2f}M/s draws={} profiler={}",
                 windowClosed ? "window-closed" : "ok", summary.frames, warmupFrames, wallSeconds, fps, fpsUpper,
                 objectsPerSecond / 1.0e6, summary.drawCalls, frameLoop_->profilerEnabled() ? "on" : "off");
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: cpu p50={:.3f} p95={:.3f}ms gpu{} p50={:.3f} p95={:.3f}ms fence p50={:.3f} "
                 "p95={:.3f}ms",
                 summary.cpuFrameMs, summary.cpuFrameP95Ms, summary.gpuApproximate ? "~" : "", summary.gpuFrameMs,
                 summary.gpuFrameP95Ms, summary.fenceWaitMs, summary.fenceWaitP95Ms);

    if (summary.segmentCount == 0) {
        return;
    }

    std::string segments;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            segments += ' ';
        }
        segments += std::format("{} p50={:.3f} p95={:.3f}ms", summary.segments[index].name,
                                summary.segments[index].medianMs, summary.segments[index].p95Ms);
    }
    NXT_LOG_INFO(Engine, FrameLoop, "benchmark: segments {}", segments);
}

void Engine::logFrameSummary() {
    const FrameSummary summary = frameLoop_->stats().summary();
    frameLoop_->stats().clear();

    if ((eventTotals_.published != 0) || (eventTotals_.dropped != 0)) {
        NXT_LOG_INFO(Engine, Event,
                     +"events: published={} processed={} dispatched={} unregistered={} invalid={} dropped={}",
                     eventTotals_.published, eventTotals_.processed, eventTotals_.dispatched, eventTotals_.unregistered,
                     eventTotals_.invalid, eventTotals_.dropped);
    }

    if ((assetTotals_.loadEvents != 0) || (assetTotals_.uploads != 0) || (assetTotals_.uploadDropped != 0) ||
        (assetTotals_.uploadDeferred != 0)) {
        NXT_LOG_INFO(Assets, Loaders,
                     "assets: loadEvents={} completed={} meshCompleted={} textureCompleted={} failed={} "
                     "meshFailed={} textureFailed={} unreferenced={} stale={} uploads={} meshUploads={} "
                     "textureUploads={} bytes={} deferred={} dropped={}",
                     assetTotals_.loadEvents, assetTotals_.loadCompleted, assetTotals_.meshCompleted,
                     assetTotals_.textureCompleted, assetTotals_.loadFailed, assetTotals_.meshFailed,
                     assetTotals_.textureFailed, assetTotals_.textureUnreferenced, assetTotals_.loadStale,
                     assetTotals_.uploads, assetTotals_.meshUploads, assetTotals_.textureUploads,
                     assetTotals_.uploadBytes, assetTotals_.uploadDeferred, assetTotals_.uploadDropped);
    }
    assetTotals_ = {};
    eventTotals_ = {};

    if (summary.frames == 0) {
        // 워밍업 중에는 버린 표본만 있어 요약할 것이 없다. 왜 로그가 없는지 알 수 있게
        // 남은 프레임 수를 알린다. clear()는 워밍업 카운터를 건드리지 않는다.
        if (frameLoop_->stats().isWarmingUp()) {
            NXT_LOG_INFO(Engine, FrameLoop, "warmup: {} frames left", frameLoop_->stats().warmupRemaining());
        }
        return;
    }

    // 평균 대신 중앙값과 p95를 남긴다. 평균은 한두 번 튀는 프레임에 끌려가서 "이 설정의
    // 비용"을 대표하지 못한다 (phase1.md §3).
    NXT_LOG_INFO(Engine, FrameLoop,
                 "frame: n={} cpu p50={:.2f} p95={:.2f}ms gpu{} p50={:.2f} p95={:.2f}ms fence p50={:.2f} "
                 "p95={:.2f}ms draws={} profiler={}",
                 summary.frames, summary.cpuFrameMs, summary.cpuFrameP95Ms, summary.gpuApproximate ? "~" : "",
                 summary.gpuFrameMs, summary.gpuFrameP95Ms, summary.fenceWaitMs, summary.fenceWaitP95Ms,
                 summary.drawCalls, frameLoop_->profilerEnabled() ? "on" : "off");

    if (summary.segmentCount == 0) {
        return;
    }

    std::string segments;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            segments += ' ';
        }
        segments += std::format("{} p50={:.2f} p95={:.2f}ms", summary.segments[index].name,
                                summary.segments[index].medianMs, summary.segments[index].p95Ms);
    }
    NXT_LOG_INFO(Engine, FrameLoop, "cpu : {}", segments);
}

renderer::World& Engine::world() noexcept {
    return world_;
}

const Scene& Engine::scene() const noexcept {
    return scene_;
}

void Engine::addObject(SceneObject object) {
    if (object.mesh.valid()) {
        NXT_LOG_ERROR(Engine, Scene, "scene object rejected: use requestMesh() when a CPU mesh handle is set");
        return;
    }

    const renderer::TextureHandle gpuTexture = findGpuTexture(object.texture);
    const math::Aabb worldBounds = math::transformed(object.localBounds, object.transform);

    world_.add(makeSceneProxy(object, object.transform, worldBounds, renderer::MeshHandle{}, gpuTexture));
    scene_.add(std::move(object));
}

void Engine::setProfilerEnabled(bool enabled) noexcept {
    frameLoop_->setProfilerEnabled(enabled);
}

bool Engine::profilerEnabled() const noexcept {
    return frameLoop_->profilerEnabled();
}

std::size_t Engine::workerCount() const noexcept {
    return scheduler_.workerCount();
}

renderer::MeshHandle Engine::createMesh(const renderer::MeshUploadData& data) {
    return renderer_->createMesh(data);
}

bool Engine::publishEvent(const event::Event& event) noexcept {
    return eventQueue_.publish(event);
}

assets::MeshHandle Engine::requestMesh(std::string path, SceneObject placement) {
    placement.mesh = {};

    if (pendingMeshes_.size() >= kMaxPendingMeshes) {
        NXT_LOG_ERROR(Assets, Loaders, "mesh request rejected: pending={} path={}", pendingMeshes_.size(), path);
        return {};
    }

    const renderer::TextureHandle gpuTexture = findGpuTexture(placement.texture);

    core::time::Timer requestTimer;
    const assets::MeshHandle handle = assetLoader_->requestMesh(std::move(path));
    if (!handle.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "mesh request rejected: loader busy");
        return handle;
    }

    placement.mesh = handle;
    pendingMeshes_.push_back(PendingMesh{
        .handle = handle,
        .placement = placement,
        .gpuTexture = gpuTexture,
        .requestTimer = requestTimer,
    });
    scene_.add(std::move(placement));
    return handle;
}

assets::TextureHandle Engine::requestTexture(std::string path) {
    if (pendingTextures_.size() >= kMaxPendingTextures) {
        NXT_LOG_ERROR(Assets, Loaders, "texture request rejected: pending={} path={}", pendingTextures_.size(), path);
        return {};
    }

    const renderer::TextureHandle gpu = renderer_->reserveTexture();
    if (!gpu.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "texture request rejected: registry full path={}", path);
        return {};
    }

    core::time::Timer requestTimer;
    const assets::TextureHandle handle = assetLoader_->requestTexture(std::move(path));
    if (!handle.valid()) {
        renderer_->destroyTexture(gpu);
        NXT_LOG_ERROR(Assets, Loaders, "texture request rejected: loader busy");
        return {};
    }

    pendingTextures_.push_back(PendingTexture{.handle = handle, .gpu = gpu, .requestTimer = requestTimer});
    return handle;
}

renderer::TextureHandle Engine::findGpuTexture(assets::TextureHandle handle) const noexcept {
    if (!handle.valid()) {
        return {};
    }

    for (const PendingTexture& pending : pendingTextures_) {
        if (pending.handle == handle) {
            return pending.gpu;
        }
    }

    for (const TextureBinding& binding : textureBindings_) {
        if (binding.cpu == handle) {
            return binding.gpu;
        }
    }

    return {};
}

void Engine::pumpAssets() {
    if (!assetLoader_) {
        return;
    }

    const assets::AsyncLoadFrameStats loaded = assetLoader_->pump();
    assetTotals_.loadEvents += loaded.events;
    assetTotals_.loadCompleted += loaded.completed;
    assetTotals_.loadFailed += loaded.failed;
    assetTotals_.loadStale += loaded.stale;
    assetTotals_.meshCompleted += loaded.meshCompleted;
    assetTotals_.textureCompleted += loaded.textureCompleted;
    assetTotals_.meshFailed += loaded.meshFailed;
    assetTotals_.textureFailed += loaded.textureFailed;
    assetTotals_.textureUnreferenced += loaded.textureUnreferenced;

    std::uint64_t byteBudget = assets::gltf::kGltfBudgets.uploadBytesPerFrame;
    std::uint32_t uploads = 0;

    // 텍스처를 먼저 올린다. 씬에 색이 먼저 나타나고, 큰 메시 업로드는 다음
    // 프레임으로 밀린다.
    for (std::size_t index = 0; index < pendingTextures_.size();) {
        PendingTexture& pending = pendingTextures_[index];
        const std::optional<assets::AssetState> state = assetManager_.state<assets::CpuImage>(pending.handle);

        if (!state) {
            // 요청이 unload됐다. 예약 GPU 슬롯도 정리한다.
            ++assetTotals_.uploadDropped;
            renderer_->destroyTexture(pending.gpu);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state == assets::AssetState::Failed) {
            // no_texture_reference는 정상적인 단색 대체이므로 dropped로 세지 않는다.
            const std::optional<assets::texture::TextureError> error =
                assetManager_.error<assets::CpuImage>(pending.handle);
            if (!error || (*error != assets::texture::TextureError::NoTextureReference)) {
                ++assetTotals_.uploadDropped;
            }
            renderer_->destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state != assets::AssetState::CpuReady) {
            ++index;
            continue;
        }

        if (uploads >= assets::gltf::kGltfBudgets.uploadsPerFrame) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        const assets::CpuImage* image = assetManager_.resolve<assets::CpuImage>(pending.handle);
        if (image == nullptr) {
            ++index;
            continue;
        }

        const rhi::Format format = (image->format == assets::texture::TexturePixelFormat::Rgba8Linear)
                                       ? rhi::Format::R8G8B8A8Unorm
                                       : rhi::Format::R8G8B8A8Srgb;

        const renderer::TextureUploadData uploadData{
            .pixels = std::as_bytes(std::span{image->pixels}),
            .width = image->width,
            .height = image->height,
            .format = format,
        };

        // 단일 자원의 절대 상한이다. 넘으면 분할하지 않고 명시적으로 실패시킨다.
        const renderer::TextureUploadPlan hardLimit =
            renderer::planTextureUpload(uploadData, assets::gltf::kGltfBudgets.uploadBytesPerFrame);
        if (!hardLimit.ok()) {
            NXT_LOG_ERROR(Renderer, Texture, "texture upload limit exceeded: error={} path={}",
                          static_cast<int>(hardLimit.error), assetManager_.path<assets::CpuImage>(pending.handle));
            ++assetTotals_.uploadDropped;
            renderer_->destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        // 이번 프레임 예산이 모자라면 다음 프레임으로 미룬다.
        if (hardLimit.stagingBytes > byteBudget) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        const core::time::Timestamp uploadStart = core::time::now();
        const bool uploaded = renderer_->fillTexture(pending.gpu, uploadData);
        const std::uint64_t uploadNs = (core::time::now() - uploadStart).ns();
        if (!uploaded) {
            // fillTexture()가 예약 슬롯을 이미 정리했다. CPU 요청만 해제한다.
            NXT_LOG_ERROR(Renderer, Texture, "texture upload failed: path={}",
                          assetManager_.path<assets::CpuImage>(pending.handle));
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        textureBindings_.push_back(TextureBinding{.cpu = pending.handle, .gpu = pending.gpu});

        NXT_LOG_INFO(Assets, Loaders,
                     "texture upload timing: handle={} path={} staging={}B mips={} upload={:.3f}ms "
                     "requestToGpuReady={:.3f}ms",
                     pending.handle.index(), assetManager_.path<assets::CpuImage>(pending.handle),
                     hardLimit.stagingBytes, hardLimit.mipLevels, nsToMs(uploadNs),
                     nsToMs(pending.requestTimer.elapsedNs()));

        byteBudget -= hardLimit.stagingBytes;
        ++uploads;
        ++assetTotals_.uploads;
        ++assetTotals_.textureUploads;
        assetTotals_.uploadBytes += hardLimit.stagingBytes;

        // GPU 게시가 끝났으므로 CPU 사본과 요청 소유권을 즉시 정리한다.
        (void)assetManager_.unload<assets::CpuImage>(pending.handle);
        pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
    }

    // 메시 업로드는 기존 경로를 유지한다.
    for (std::size_t index = 0; index < pendingMeshes_.size();) {
        PendingMesh& pending = pendingMeshes_[index];
        const std::optional<assets::AssetState> state = assetManager_.state<assets::CpuMesh>(pending.handle);

        if (!state) {
            ++assetTotals_.uploadDropped;
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state == assets::AssetState::Failed) {
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state != assets::AssetState::CpuReady) {
            ++index;
            continue;
        }

        if (uploads >= assets::gltf::kGltfBudgets.uploadsPerFrame) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        const assets::CpuMesh* mesh = assetManager_.resolve<assets::CpuMesh>(pending.handle);
        if (mesh == nullptr) {
            ++index;
            continue;
        }

        const renderer::MeshUploadData uploadData{
            .vertices = std::as_bytes(std::span{mesh->vertices}),
            .vertexStride = static_cast<std::uint32_t>(sizeof(assets::CpuVertex)),
            .indices = mesh->indices,
        };

        // 단일 자원의 절대 상한이다. 넘으면 분할하지 않고 명시적으로 실패시킨다.
        const renderer::MeshUploadPlan hardLimit =
            renderer::planMeshUpload(uploadData, assets::gltf::kGltfBudgets.uploadBytesPerFrame);
        if (!hardLimit.ok()) {
            NXT_LOG_ERROR(Renderer, Mesh, "mesh upload limit exceeded: error={} path={}",
                          static_cast<int>(hardLimit.error), assetManager_.path<assets::CpuMesh>(pending.handle));
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        // 이번 프레임 예산이 모자라면 다음 프레임으로 미룬다.
        if (hardLimit.layout.stagingBytes > byteBudget) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        // upload()가 fence를 기다린 뒤 반환하므로, 이 시점은 GPU 완료 후이다.
        const core::time::Timestamp uploadStart = core::time::now();
        const renderer::MeshHandle gpuMesh = renderer_->createMesh(uploadData);
        const std::uint64_t uploadNs = (core::time::now() - uploadStart).ns();
        if (!gpuMesh.valid()) {
            NXT_LOG_ERROR(Renderer, Mesh, "mesh upload failed: path={}",
                          assetManager_.path<assets::CpuMesh>(pending.handle));
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        const math::Mat4 worldTransform = pending.placement.transform * columnMajorMat4(mesh->transform);
        const math::Aabb worldBounds = math::transformed(cpuBoundsToAabb(mesh->bounds), worldTransform);
        world_.add(makeSceneProxy(pending.placement, worldTransform, worldBounds, gpuMesh, pending.gpuTexture));

        NXT_LOG_INFO(Assets, Loaders,
                     "mesh upload timing: handle={} path={} staging={}B vertex={}B index={}B upload={:.3f}ms "
                     "requestToGpuReady={:.3f}ms",
                     pending.handle.index(), assetManager_.path<assets::CpuMesh>(pending.handle),
                     hardLimit.layout.stagingBytes, hardLimit.layout.vertexBytes, hardLimit.layout.indexBytes,
                     nsToMs(uploadNs), nsToMs(pending.requestTimer.elapsedNs()));

        byteBudget -= hardLimit.layout.stagingBytes;
        ++uploads;
        ++assetTotals_.uploads;
        ++assetTotals_.meshUploads;
        assetTotals_.uploadBytes += hardLimit.layout.stagingBytes;

        // GPU 게시가 끝났으므로 CPU 사본과 요청 소유권을 즉시 정리한다.
        (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
        pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

Engine::PumpResult Engine::pumpFrame() {
    window_->pollEvents();
    if (!window_->isOpen()) {
        return PumpResult::WindowClosed;
    }

    // 이전 프레임에 제출한 잡이 모두 끝난 뒤, 그 사이 발행된 이벤트를 처리한다.
    // 새 프레임을 기록하기 전에 실행하므로 핸들러 결과가 이번 프레임에 반영된다.
    scheduler_.waitIdle();
    const event::EventFrameStats events = eventQueue_.consume(eventDispatcher_);
    eventTotals_.published += events.published;
    eventTotals_.processed += events.processed;
    eventTotals_.dispatched += events.dispatched;
    eventTotals_.unregistered += events.unregistered;
    eventTotals_.invalid += events.invalid;
    eventTotals_.dropped += events.dropped;

    // 완료된 파싱을 반영하고, 예산 안에서 GPU 업로드·World 게시를 한다.
    pumpAssets();

    // 최소화. 그릴 영역이 없어 acquire가 계속 실패하므로 프레임을 부르지 않는다.
    // pollEvents는 이벤트를 기다리지 않고 즉시 돌아오므로, 여기서 쉬지 않으면 CPU를 100% 쓴다.
    if ((window_->width() == 0) || (window_->height() == 0)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        return PumpResult::Skipped;
    }

    // 창 크기와 swapchain 크기가 다르면 낡은 것이다. fence 대기는 recreate가 한다.
    const rhi::Extent2D windowExtent{window_->width(), window_->height()};
    const rhi::Extent2D extent = swapchain_->extent();
    if ((windowExtent.width != extent.width) || (windowExtent.height != extent.height)) {
        frameLoop_->recreate(windowExtent);
    }

    // acquire/present가 out-of-date를 돌려주는 경우. 루프는 스스로 고치지 않고
    // 여기서 recreate를 부른다 (frame.md §6).
    if (frameLoop_->frame() == FrameLoop::Status::OutOfDate) {
        NXT_LOG_INFO(Engine, FrameLoop, "swapchain out of date: recreating");
        frameLoop_->recreate(windowExtent);
        return PumpResult::Skipped;
    }

    return PumpResult::Presented;
}

} // namespace nxt::engine
