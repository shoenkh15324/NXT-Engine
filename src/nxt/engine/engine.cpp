#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/scene/scene_proxy_bridge.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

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

/// @brief 입력 dt 상한이다. 최소화·일시 정지 뒤 복귀할 때 카메라가 튀지 않게 한다.
constexpr float kMaxInputDeltaSeconds = 0.1f;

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

/// @brief Window의 입력 상태를 renderer 입력으로 번역한다.
[[nodiscard]]
renderer::CameraInput makeCameraInput(const platform::input::InputState& state) noexcept {
    return renderer::CameraInput{
        .forward = state.down(platform::input::Key::W),
        .backward = state.down(platform::input::Key::S),
        .left = state.down(platform::input::Key::A),
        .right = state.down(platform::input::Key::D),
        .lookDeltaX = state.mouseDeltaX,
        .lookDeltaY = state.mouseDeltaY,
        .zoomDelta = state.wheelDelta,
    };
}

/// @brief RenderFeatures에 따라 투영 행렬을 만든다 (3-B4, 3-D3).
///
/// 정사영의 높이는 원근 화면과 같은 구도를 주려고 eye-target 거리에서 구한다.
[[nodiscard]]
math::Mat4 makeProjection(const renderer::Camera& camera, const RenderFeatures& features) noexcept {
    if (!features.projectionEnabled) {
        return math::Mat4{};
    }
    if (features.projectionMode == ProjectionMode::Perspective) {
        return camera.projection();
    }

    const math::Vec3 delta{camera.target.x - camera.eye.x, camera.target.y - camera.eye.y,
                           camera.target.z - camera.eye.z};
    const float distance = std::sqrt((delta.x * delta.x) + (delta.y * delta.y) + (delta.z * delta.z));
    const float halfHeight = std::tan(camera.fovYRadians * 0.5f) * distance;
    return math::orthographic(halfHeight, camera.aspect, camera.nearPlane, camera.farPlane);
}

} // namespace

std::string describeRenderFeatures(const RenderFeatures& features) {
    const auto onOff = [](bool value) { return value ? "on" : "off"; };
    return std::format("culling={} depth={} transform={} camera={} projection={} view={} control={} profiler={}",
                       onOff(features.culling), onOff(features.depthEnabled), onOff(features.transformEnabled),
                       onOff(features.cameraEnabled), onOff(features.projectionEnabled),
                       (features.projectionMode == ProjectionMode::Orthographic) ? "2d" : "perspective",
                       onOff(features.cameraControl), onOff(features.profiler));
}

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
    // renderer_ 참조가 필요하므로 renderer_ 생성 뒤에 초기화한다.

    // 파이프라인이 두 부착물의 형식을 알아야 하므로 swapchain 뒤에 만든다. 깊이 형식은
    // 프레임 루프가 이미지를 만들 때 쓰는 값과 같아야 한다. 렌더러는 컬링을 스케줄러에
    // 맡기므로 스케줄러보다 먼저 파괴되어야 한다 (멤버 선언 순서).
    renderer_ =
        std::make_unique<renderer::Renderer>(*device_, scheduler_, swapchain_->format(), FrameLoop::kDepthFormat,
                                             desc.features.depthEnabled, desc.vertexShader, desc.fragmentShader);

    // 애셋 로더는 renderer_·world_·scene_ 참조가 필요하다.
    // 3-C4: 배치 변환 on/off는 에셋 로더가 만드는 World 경계와 모델 행렬에 함께
    // 적용되어야 컬링과 그리기가 일치한다. addObject 경로도 같은 값을 쓴다.
    transformEnabled_ = desc.features.transformEnabled;
    assetLoader_ = std::make_unique<AssetLoader>(*renderer_, world_, scene_,
                                                 AssetLoaderDesc{
                                                     .contentRoot = desc.contentRoot,
                                                     .loadWorkerCount = desc.loadWorkerCount,
                                                     .transformEnabled = desc.features.transformEnabled,
                                                     .uploadBytesPerFrame = desc.uploadBytesPerFrame,
                                                 });
    assetLoader_->start();

    // 첫 씬도 세대 1에 묶는다. 전달하지 않으면 로더의 현재 세대(0)와 달라
    // 첫 씬의 완료가 모두 stale로 폐기된다 (2-C5).
    assetLoader_->setSceneGeneration(sceneGeneration_);
    NXT_LOG_INFO(Assets, Loaders, "load worker pool ready: workers={}", assetLoader_->workerCount());

    // 프레임 루프는 렌더러와 월드를 참조로 잡는다. 둘 다 프레임 루프보다 오래
    // 살아야 하므로 멤버 선언 순서도 그에 맞춘다.
    renderer::Renderer* sceneRenderer = renderer_.get();
    renderer::World* sceneWorld = &world_;
    renderer::DrawList* sceneDrawList = &drawList_;
    renderer::Camera* sceneCamera = &camera_;
    const bool culling = desc.features.culling;

    // 3-A4: --camera off 비교는 같은 콘텐츠에서 카메라 연산만 빼는 것이다. 생성
    // 시점의 swapchain aspect로 행렬을 한 번 계산해 두고, 프레임 경로는 그 값을
    // 그대로 쓴다. 렌더 결과와 draw call 수는 켠 실행과 같다.
    cameraEnabled_ = desc.features.cameraEnabled;
    const bool cameraEnabled = cameraEnabled_;

    // 3-B3: 생성 시점에도 실제 swapchain extent로 aspect를 맞춘다. --camera off는
    // 이 값을 캐시하므로 창이 16:9가 아니어도 화면 비율과 투영이 어긋나지 않는다.
    updateCameraAspect();
    const RenderFeatures features = desc.features;
    const math::Mat4 cachedView = camera_.view();
    const math::Mat4 cachedProjection = makeProjection(camera_, features);
    const math::Frustum cachedFrustum = math::Frustum::fromViewProjection(cachedProjection * cachedView);

    // 3-A5: 입력 컨트롤러는 카메라를 참조한다. 카메라는 frameLoop_보다 먼저
    // 선언되어 있으므로 수명이 안전하다. cameraEnabled=false면 프레임 경로가
    // 캐시된 행렬을 쓰므로 입력을 받아도 화면에 반영되지 않는다.
    if (desc.features.cameraControl && desc.features.cameraEnabled) {
        cameraController_.emplace(camera_, desc.cameraMoveSpeed, desc.cameraLookSensitivity,
                                  renderer::CameraController::kDefaultZoomSensitivity);
        NXT_LOG_INFO(Engine, None, "camera input: enabled (speed={} units/s, sensitivity={} rad/px)",
                     desc.cameraMoveSpeed, desc.cameraLookSensitivity);
    } else if (desc.features.cameraControl) {
        NXT_LOG_WARN(Engine, None, "camera input ignored: cameraEnabled is false");
    }

    frameLoop_ = FrameLoop::create(
        *device_, *swapchain_,
        [sceneRenderer, sceneWorld, sceneDrawList, sceneCamera, culling, cameraEnabled, features, cachedView,
         cachedProjection, cachedFrustum](rhi::CommandEncoder& encoder, const FrameTarget& target) {
            math::Mat4 view = cachedView;
            math::Mat4 projection = cachedProjection;
            math::Frustum cameraFrustum = cachedFrustum;

            if (cameraEnabled) {
                NXT_PROFILE_SCOPE("camera");

                // 3-B3: 리사이즈 경로가 이미 갱신했지만, 프레임이 보는
                // swapchain extent를 권위 값으로 삼아 매 프레임 다시 맞춘다.
                // 0 크기면 setAspectFromSize()가 이전 aspect를 유지한다.
                (void)renderer::setAspectFromSize(*sceneCamera, target.extent.width, target.extent.height);

                view = sceneCamera->view();
                // 3-B4: --projection off는 원근 행렬을 단위 행렬로 바꿔 뷰 공간
                // 좌표를 그대로 clip 공간으로 보낸다. 컬링 프러스텀도 같은 변환에서
                // 뽑아 on/off가 같은 경로를 쓰게 한다.
                projection = makeProjection(*sceneCamera, features);
                cameraFrustum = math::Frustum::fromViewProjection(projection * view);
            }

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
                                             .frameIndex = target.frameIndex,
                                             .view = view,
                                             .projection = projection,
                                             .drawList = sceneDrawList->objects(),
                                         },
                                         *sceneWorld);
        });

    frameLoop_->setProfilerEnabled(desc.features.profiler);
    renderer_->setResourceDeletion(&frameLoop_->deletion());
    NXT_LOG_INFO(Engine, None, "features: {}", describeRenderFeatures(desc.features));
}

void Engine::updateCameraAspect() noexcept {
    const rhi::Extent2D extent = swapchain_->extent();
    (void)renderer::setAspectFromSize(camera_, extent.width, extent.height);
}

Engine::~Engine() {
    // 애셋 로더를 먼저 종료한다. renderer_가 살아 있을 때 예약 GPU 슬롯을 정리해야 한다.
    if (assetLoader_) {
        assetLoader_->shutdown();
    }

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

BenchmarkResult Engine::runBenchmark(std::size_t warmupFrames, std::size_t frames,
                                     const std::function<void(std::size_t)>& onMeasuredFrame) {
    // warmup 값을 적용하고 이전 표본을 버린다. run()과 달리 중간 요약을 찍지 않아
    // 로그 I/O가 측정 구간에 섞이지 않는다.
    frameLoop_->resetStats(warmupFrames);

    const std::size_t totalFrames = warmupFrames + frames;
    core::time::Timestamp measureStart = core::time::now();
    std::size_t presented = 0;
    bool windowClosed = false;

    // 실행 중 최대 생존 자원이다. 워밍업까지 포함해 로딩 피크를 잡는다. 표본은
    // frame()이 끝난 뒤에 읽으므로 프레임 CPU 시간에 섞이지 않는다.
    std::uint64_t peakCpuBytes = 0;
    std::uint64_t peakGpuBytes = 0;
    std::size_t peakMeshes = 0;
    std::size_t peakTextures = 0;
    std::size_t peakReservedTextures = 0;
    std::size_t peakSceneObjects = 0;
    std::size_t peakWorldObjects = 0;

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

        const ResourceSnapshot sample = resourceSnapshot();
        peakCpuBytes = std::max(peakCpuBytes, sample.meshCpuBytes + sample.textureCpuBytes);
        peakGpuBytes = std::max(peakGpuBytes, sample.gpuMeshBytes + sample.gpuTextureBytes);
        peakMeshes = std::max(peakMeshes, sample.gpuMeshes);
        peakTextures = std::max(peakTextures, sample.gpuTextures);
        peakReservedTextures = std::max(peakReservedTextures, sample.reservedGpuTextures);
        peakSceneObjects = std::max(peakSceneObjects, sample.sceneObjects);
        peakWorldObjects = std::max(peakWorldObjects, sample.worldObjects);

        if (presented == warmupFrames) {
            // 워밍업이 끝난 시점부터 벽시계 시간을 잰다. fps는 이 구간의 실제
            // 프레임률이므로 FIFO에서는 주사율 상한이 그대로 드러난다.
            measureStart = core::time::now();
        }

        if ((presented > warmupFrames) && onMeasuredFrame) {
            // 전환 주입 같은 앱 작업은 다음 프레임 전에 실행된다. 이 시간은
            // 방금 제시한 프레임의 표본에 들어가지 않는다.
            onMeasuredFrame(presented - warmupFrames - 1);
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

    // 2-D2: 요청·업로드 총계와 실행 중 최대 생존 자원을 같은 리포트에 남긴다.
    const AssetLoader::AssetTotals& totals = assetLoader_->totals();
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: assets loadEvents={} completed={} failed={} stale={} meshCompleted={} "
                 "textureCompleted={} meshFailed={} textureFailed={} uploads={} meshUploads={} "
                 "textureUploads={} bytes={} deferred={} dropped={}",
                 totals.loadEvents, totals.loadCompleted, totals.loadFailed, totals.loadStale, totals.meshCompleted,
                 totals.textureCompleted, totals.meshFailed, totals.textureFailed, totals.uploads, totals.meshUploads,
                 totals.textureUploads, totals.uploadBytes, totals.uploadDeferred, totals.uploadDropped);

    BenchmarkResult benchmarkResult;
    benchmarkResult.windowClosed = windowClosed;
    benchmarkResult.warmupFrames = warmupFrames;
    benchmarkResult.summary = summary;
    benchmarkResult.assetTotals = totals;
    benchmarkResult.peakCpuBytes = peakCpuBytes;
    benchmarkResult.peakGpuBytes = peakGpuBytes;
    benchmarkResult.peakMeshes = peakMeshes;
    benchmarkResult.peakTextures = peakTextures;
    benchmarkResult.peakReservedTextures = peakReservedTextures;
    benchmarkResult.peakSceneObjects = peakSceneObjects;
    benchmarkResult.peakWorldObjects = peakWorldObjects;
    benchmarkResult.wallSeconds = wallSeconds;
    benchmarkResult.fps = fps;
    benchmarkResult.fpsUpper = fpsUpper;

    assetLoader_->clearTotals();
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: memory peak cpu={}B gpu={}B meshes={} textures={} reservedTextures={} "
                 "sceneObjects={} worldObjects={}",
                 peakCpuBytes, peakGpuBytes, peakMeshes, peakTextures, peakReservedTextures, peakSceneObjects,
                 peakWorldObjects);

    if (summary.segmentCount == 0) {
        return benchmarkResult;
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
    return benchmarkResult;
}

std::size_t Engine::runFrames(std::size_t frames) {
    std::size_t presented = 0;
    while (presented < frames) {
        const PumpResult result = pumpFrame();
        if (result == PumpResult::WindowClosed) {
            break;
        }
        if (result == PumpResult::Presented) {
            ++presented;
        }
    }
    return presented;
}

void Engine::requestCaptureAt(std::size_t presentedFrame) noexcept {
    captureAtFrame_ = presentedFrame;
}

std::optional<CapturedFrame> Engine::takeCapturedFrame() {
    return frameLoop_->takeCapturedFrame();
}

ResourceSnapshot Engine::resourceSnapshot() const noexcept {
    const assets::AssetManagerStats cpu = assetLoader_->assetStats();
    const renderer::MeshRegistryStats meshes = renderer_->meshStats();
    const renderer::TextureRegistryStats textures = renderer_->textureStats();

    return ResourceSnapshot{
        .liveMeshRequests = cpu.liveRequests,
        .cpuReadyMeshes = cpu.cpuReady,
        .meshCpuBytes = cpu.cpuBytes,
        .liveTextureRequests = cpu.liveTextureRequests,
        .cpuReadyTextures = cpu.cpuImages,
        .textureCpuBytes = cpu.cpuImageBytes,
        .gpuMeshes = meshes.count,
        .gpuMeshBytes = meshes.gpuBytes,
        .gpuTextures = textures.count,
        .reservedGpuTextures = textures.reserved,
        .gpuTextureBytes = textures.gpuBytes,
        .sceneObjects = scene_.objectCount(),
        .worldObjects = world_.objectCount(),
    };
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

    const auto& assetStats = assetLoader_->totals();
    if ((assetStats.loadEvents != 0) || (assetStats.uploads != 0) || (assetStats.uploadDropped != 0) ||
        (assetStats.uploadDeferred != 0)) {
        NXT_LOG_INFO(Assets, Loaders,
                     "assets: loadEvents={} completed={} meshCompleted={} textureCompleted={} failed={} "
                     "meshFailed={} textureFailed={} unreferenced={} stale={} uploads={} meshUploads={} "
                     "textureUploads={} bytes={} deferred={} dropped={}",
                     assetStats.loadEvents, assetStats.loadCompleted, assetStats.meshCompleted,
                     assetStats.textureCompleted, assetStats.loadFailed, assetStats.meshFailed,
                     assetStats.textureFailed, assetStats.textureUnreferenced, assetStats.loadStale, assetStats.uploads,
                     assetStats.meshUploads, assetStats.textureUploads, assetStats.uploadBytes,
                     assetStats.uploadDeferred, assetStats.uploadDropped);
    }
    assetLoader_->clearTotals();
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

renderer::Camera& Engine::camera() noexcept {
    return camera_;
}

const Scene& Engine::scene() const noexcept {
    return scene_;
}

void Engine::addObject(SceneObject object) {
    if (object.mesh.valid()) {
        NXT_LOG_ERROR(Engine, Scene, "scene object rejected: use requestMesh() when a CPU mesh handle is set");
        return;
    }

    const renderer::TextureHandle gpuTexture = assetLoader_->findGpuTexture(object.texture);
    const math::Mat4 model = transformEnabled_ ? object.transform : math::Mat4{};
    const math::Aabb worldBounds = math::transformed(object.localBounds, model);

    world_.add(makeSceneProxy(object, model, worldBounds, renderer::MeshHandle{}, gpuTexture));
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

assets::MeshHandle Engine::requestMesh(std::string path, SceneObject placement, assets::AssetOwnership ownership) {
    return assetLoader_->requestMesh(std::move(path), placement, ownership, sceneGeneration_);
}

assets::TextureHandle Engine::requestTexture(std::string path, assets::AssetOwnership ownership) {
    return assetLoader_->requestTexture(std::move(path), ownership, sceneGeneration_);
}

std::size_t Engine::unloadScene() noexcept {
    // 1. World에서 모든 SceneProxy 제거 (draw 대상에서 제외).
    world_.clear();

    // 2. Scene이 소유한 CPU 자산 핸들을 복사한 뒤 Scene을 비운다.
    //    span을 그대로 두고 clear()하면 Scene의 vector 저장소를 가리키는
    //    view가 무효가 되므로 값으로 복사한다.
    const std::vector<assets::MeshHandle> ownedMeshes(scene_.ownedMeshes().begin(), scene_.ownedMeshes().end());
    const std::vector<assets::TextureHandle> ownedTextures(scene_.ownedTextures().begin(),
                                                           scene_.ownedTextures().end());
    scene_.clear();

    // 3. 사라진 씬에 게시할 예정이던 로딩을 취소한다. 씬 소유 핸들을 unload하기
    //    전에 불러야 ownershipOf()가 Scene을 돌려준다 (2-C5).
    assetLoader_->cancelPendingSceneWork();

    // 4. Scene 소유 CPU 자산을 AssetManager에서 해제한다.
    //    공유 자원(App 소유)은 건드리지 않는다.
    std::size_t unloaded = 0;
    for (const assets::MeshHandle& handle : ownedMeshes) {
        assetLoader_->unloadMesh(handle);
        ++unloaded;
    }
    for (const assets::TextureHandle& handle : ownedTextures) {
        assetLoader_->unloadTexture(handle);
        ++unloaded;
    }

    // 5. 사라진 씬의 CPU→GPU 바인딩을 제거해 전환마다 누적되지 않게 한다.
    assetLoader_->releaseSceneTextureBindings(ownedTextures);

    // 6. 씬 소유 GPU 자원을 마지막 사용 프레임 뒤로 미뤄 파괴한다 (2-C4).
    //    World draw 참조를 제거한 뒤이므로 신규 프레임은 이 자원을 쓰지 않는다.
    assetLoader_->unloadSceneGpu(frameLoop_->lastSubmittedFrameIndex());
    return unloaded;
}

uint32_t Engine::switchScene() noexcept {
    // 1. 현재 씬 unload
    (void)unloadScene();

    // 2. 씬 세대 증가
    ++sceneGeneration_;

    // 3. AssetLoader에 새 씬 세대 알림
    assetLoader_->setSceneGeneration(sceneGeneration_);

    return sceneGeneration_;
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
    assetLoader_->pump();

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
        // 3-B3: swapchain이 새 extent를 확정한 뒤 aspect를 즉시 갱신한다. Camera는
        // 투영 행렬을 캐시하지 않으므로 같은 호출의 frame()부터 새 값이 쓰인다.
        if (cameraEnabled_) {
            updateCameraAspect();
        }
    }

    // 3-A5: 렌더 직전에 입력을 반영한다. FrameLoop 람다가 이 카메라로 view와
    // projection을 계산하므로 같은 프레임에 반영된다.
    if (cameraController_) {
        const float deltaSeconds =
            std::min(static_cast<float>(inputTimer_.elapsedMs()) / 1000.0f, kMaxInputDeltaSeconds);
        inputTimer_.reset();

        const platform::input::InputState state = window_->inputState();

        // C는 캡처 토글, Esc는 해제다.
        if (state.pressed(platform::input::Key::C)) {
            window_->setCursorCaptured(!window_->isCursorCaptured());
            NXT_LOG_INFO(Engine, None, "camera capture toggled: {}", window_->isCursorCaptured());
        }
        if (state.pressed(platform::input::Key::Escape)) {
            window_->setCursorCaptured(false);
            NXT_LOG_INFO(Engine, None, "camera capture released via Escape");
        }

        renderer::CameraInput cameraInput = makeCameraInput(state);

        // 마우스 회전은 플랫폼이 이미 게이트한다(포인터가 창 위에 있거나 캡처 중일 때만
        // 델타를 채운다). 여기서 캡처 여부로 다시 0으로 만들지 않는다.

        const renderer::CameraError error = cameraController_->update(cameraInput, deltaSeconds);
        if (error != renderer::CameraError::None) {
            NXT_LOG_DEBUG(Engine, None, "camera input rejected: error={}", static_cast<int>(error));
        }
    }

    // 3-D0-2: 예약한 제시 프레임에 프레임 루프가 캡처를 기록하게 한다.
    if (captureAtFrame_.has_value() && (*captureAtFrame_ == presentedFrames_)) {
        frameLoop_->requestCapture();
    }

    // acquire/present가 out-of-date를 돌려주는 경우. 루프는 스스로 고치지 않고
    // 여기서 recreate를 부른다 (frame.md §6).
    if (frameLoop_->frame() == FrameLoop::Status::OutOfDate) {
        NXT_LOG_INFO(Engine, FrameLoop, "swapchain out of date: recreating");
        frameLoop_->recreate(windowExtent);
        // 3-B3: acquire/present가 낡았다고 알린 경우에도 다음 프레임 전에 aspect를 맞춘다.
        if (cameraEnabled_) {
            updateCameraAspect();
        }
        return PumpResult::Skipped;
    }

    ++presentedFrames_;
    return PumpResult::Presented;
}

} // namespace nxt::engine
