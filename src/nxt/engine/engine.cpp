#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/features/device_features.hpp>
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

/// @brief 나노초를 밀리초 실수로 바꾼다. TF LUT 업로드 시간 로그에 쓴다.
constexpr double nsToMs(std::uint64_t nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / 1.0e6;
}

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

[[nodiscard]]
std::optional<std::int64_t> parameterInteger(const assets::dataset::DataParameterState& state,
                                             assets::dataset::DataParameterId id) {
    assets::dataset::DataParameterValue value{};
    if (!state.get(id, value).ok()) {
        return std::nullopt;
    }
    const auto* integer = std::get_if<std::int64_t>(&value);
    return (integer != nullptr) ? std::optional<std::int64_t>{*integer} : std::nullopt;
}

[[nodiscard]]
std::optional<std::string> parameterString(const assets::dataset::DataParameterState& state,
                                           assets::dataset::DataParameterId id) {
    assets::dataset::DataParameterValue value{};
    if (!state.get(id, value).ok()) {
        return std::nullopt;
    }
    const auto* text = std::get_if<std::string>(&value);
    return (text != nullptr) ? std::optional<std::string>{*text} : std::nullopt;
}

/// @brief CLI·헤드리스가 넘긴 DataParameterState를 시작 RenderFeatures에 반영한다 (6-C5).
void applyDataParametersToFeatures(const assets::dataset::DataParameterState& state, RenderFeatures& features) {
    if (const std::optional<std::int64_t> volumeSize =
            parameterInteger(state, assets::dataset::DataParameterId::VolumeSize);
        volumeSize.has_value() && (*volumeSize >= 0) &&
        (*volumeSize <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))) {
        features.volumeSize = static_cast<std::uint32_t>(*volumeSize);
    }
    if (const std::optional<std::int64_t> raySteps =
            parameterInteger(state, assets::dataset::DataParameterId::RayMarchSteps);
        raySteps.has_value() && (*raySteps >= 0) &&
        (*raySteps <= static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max()))) {
        features.rayMarchSteps = static_cast<std::uint32_t>(*raySteps);
    }
    if (const std::optional<std::string> presetName =
            parameterString(state, assets::dataset::DataParameterId::TransferFunctionPreset);
        presetName.has_value()) {
        if (const std::optional<renderer::TransferFunctionPreset> preset =
                renderer::transferFunctionPresetFromName(*presetName);
            preset.has_value()) {
            features.transferPreset = *preset;
        }
    }
}

/// @brief RenderFeatures와 기본 TF 모델에서 중립 파라미터 초기 상태를 만든다 (6-C5).
[[nodiscard]]
assets::dataset::DataParameterState makeInitialDataParameterState(const RenderFeatures& features) {
    assets::dataset::DataParameterState state;
    (void)state.set(assets::dataset::DataParameterId::VolumeSize,
                    std::int64_t{static_cast<std::int64_t>(features.volumeSize)});
    (void)state.set(assets::dataset::DataParameterId::RayMarchSteps,
                    std::int64_t{static_cast<std::int64_t>(features.rayMarchSteps)});
    (void)state.set(assets::dataset::DataParameterId::TransferFunctionPreset,
                    std::string{renderer::volumeTransferPresetName(features.transferPreset)});
    const renderer::TransferFunctionModel presetModel =
        renderer::transferFunctionPresetModel(features.transferPreset);
    (void)state.set(assets::dataset::DataParameterId::ColormapPreset,
                    std::string{renderer::colormapPresetName(presetModel.colormap)});
    return state;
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

/// @brief EngineDesc와 유효 기능에서 Renderer 생성 설정을 조립한다 (5-C2).
///
/// Engine 생성자 안에 긴 지정 초기화를 두지 않고 그룹 단위로 매핑한다.
[[nodiscard]]
renderer::RendererDesc makeRendererDesc(const EngineDesc& desc, const RenderFeatures& features, rhi::Format colorFormat,
                                        bool multipassSupported) noexcept {
    return renderer::RendererDesc{
        .target =
            renderer::RendererTargetDesc{
                .colorFormat = colorFormat,
                .depthFormat = FrameLoop::kDepthFormat,
                .depthEnabled = features.depthEnabled,
                .offscreenEnabled = features.multipass && multipassSupported,
            },
        .features =
            renderer::RendererFeatureDesc{
                .instancingEnabled = features.instancing,
                .bindless = features.bindless,
                .indirect = features.indirect,
                .asyncCompute = features.asyncCompute,
                .transferQueue = features.transferQueue,
                .gpuCull = features.gpuCull,
                .indirectVerify = features.indirectVerify,
                .multiIndirect = features.multiIndirect,
                .compute = features.compute,
                .particleCount = features.particleCount,
                .volumetric = features.volumetric,
                .rayMarchSteps = features.rayMarchSteps,
                .volumeSize = features.volumeSize,
            },
        .shaders =
            renderer::RendererShaderSet{
                .indirectCompute = desc.indirectComputeShader,
                .postProcessCompute = desc.postProcessComputeShader,
                .indirectCullCompute = desc.indirectCullComputeShader,
                .iblIrradianceCompute = desc.iblIrradianceComputeShader,
                .iblPrefilterCompute = desc.iblPrefilterComputeShader,
                .iblBrdfCompute = desc.iblBrdfComputeShader,
                .particleUpdateCompute = desc.particleUpdateComputeShader,
                .volumeUpdateCompute = desc.volumeUpdateComputeShader,
                .particleRenderVertex = desc.particleRenderVertexShader,
                .particleRenderFragment = desc.particleRenderFragmentShader,
                .sceneVertex = desc.vertexShader,
                .sceneFragment = desc.fragmentShader,
                .sceneInstancedVertex = desc.instancedVertexShader,
                .sceneIndirectVertex = desc.indirectVertexShader,
                .sceneIndirectFragment = desc.indirectFragmentShader,
                .perTextureVertex = desc.perTextureVertexShader,
                .perTextureFragment = desc.perTextureFragmentShader,
                .perTextureInstancedVertex = desc.perTextureInstancedVertexShader,
                .perTextureIndirectVertex = desc.perTextureIndirectVertexShader,
                .perTextureIndirectFragment = desc.perTextureIndirectFragmentShader,
                .skyVertex = desc.skyVertexShader,
                .skyFragment = desc.skyFragmentShader,
                .skyCubemapFragment = desc.skyCubemapFragmentShader,
                .gridVertex = desc.gridVertexShader,
                .gridFragment = desc.gridFragmentShader,
                .shadowVertex = desc.shadowVertexShader,
                .shadowFragment = desc.shadowFragmentShader,
                .postProcessVertex = desc.postProcessVertexShader,
                .bloomExtractFragment = desc.bloomExtractFragmentShader,
                .bloomBlurFragment = desc.bloomBlurFragmentShader,
                .tonemapFragment = desc.tonemapFragmentShader,
                .volumeSampleCompute = desc.volumeSampleComputeShader,
                .volumeRayMarchFragment = desc.volumeRayMarchFragmentShader,
                .uiVertex = desc.uiVertexShader,
                .uiFragment = desc.uiFragmentShader,
            },
        .shadow =
            renderer::RendererShadowDesc{
                .enabled = features.shadow,
                .size = features.shadowSize,
                .pcfEnabled = features.shadowPcf,
            },
        .ibl =
            renderer::RendererIblDesc{
                .enabled = features.ibl,
                .irradianceSize = features.iblIrradianceSize,
                .prefilterSize = features.iblPrefilterSize,
                .prefilterMipLevels = features.iblPrefilterMipLevels,
                .brdfLutSize = features.iblBrdfLutSize,
            },
        .postProcess =
            renderer::RendererPostProcessDesc{
                .enabled = features.postprocess,
                .exposure = features.exposure,
            },
        .uiEnabled = features.ui,
    };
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
    NXT_LOG_INFO(Engine, None, "device features: {}", describeDeviceFeatures(device_->features()));

    // 5-C1: 전용 큐를 요청했지만 장치가 지원하지 않으면 단일 그래픽스 큐로 폴백한다.
    RenderFeatures effectiveFeatures = desc.features;
    bool dataParametersValid = false;
    if (desc.dataParameters.has_value()) {
        const assets::dataset::DataParameterError validation =
            assets::dataset::validateDataParameterState(*desc.dataParameters);
        if (validation.ok()) {
            dataParametersValid = true;
            applyDataParametersToFeatures(*desc.dataParameters, effectiveFeatures);
        } else {
            NXT_LOG_WARN(Engine, None, "data parameters rejected error={} key={}",
                         assets::dataset::toString(validation.code), validation.key);
        }
    }
    if (effectiveFeatures.asyncCompute && !device_->features().hasDedicatedComputeQueue()) {
        NXT_LOG_WARN(Engine, None,
                     "async compute requested but no dedicated compute queue; falling back to graphics queue");
        effectiveFeatures.asyncCompute = false;
    }
    if (effectiveFeatures.transferQueue && !device_->features().hasDedicatedTransferQueue()) {
        NXT_LOG_WARN(Engine, None,
                     "transfer queue requested but no dedicated transfer queue; falling back to graphics queue");
        effectiveFeatures.transferQueue = false;
    }
    const bool gpuCullSupported =
        effectiveFeatures.gpuCull && device_->features().supportsGpuCull() && !desc.indirectCullComputeShader.empty();
    if (effectiveFeatures.gpuCull && !gpuCullSupported) {
        NXT_LOG_WARN(Engine, None,
                     "gpu cull requested but drawIndirectCount/cull shader is unavailable; "
                     "falling back to 5-B3 CPU indirect path");
        effectiveFeatures.gpuCull = false;
        if (device_->features().drawIndirect) {
            effectiveFeatures.indirect = true;
        }
    }
    if (effectiveFeatures.multiIndirect) {
        const bool indirectShadersPresent =
            effectiveFeatures.bindless
                ? (!desc.indirectVertexShader.empty() && !desc.indirectFragmentShader.empty())
                : (!desc.perTextureIndirectVertexShader.empty() && !desc.perTextureIndirectFragmentShader.empty());
        const bool multiIndirectSupported = device_->features().supportsMultiIndirect() &&
                                            !desc.indirectCullComputeShader.empty() && indirectShadersPresent;
        if (device_->features().drawIndirect) {
            effectiveFeatures.indirect = true;
        }
        if (!multiIndirectSupported) {
            NXT_LOG_WARN(Engine, None,
                         "multi indirect requested but drawIndirectCount/shaderDrawParameters/shaders are "
                         "unavailable; falling back to 5-B path");
            effectiveFeatures.multiIndirect = false;
        }
    }

    if ((effectiveFeatures.skybox == renderer::SkyboxMode::Cubemap) &&
        (!effectiveFeatures.ibl || desc.skyCubemapFragmentShader.empty())) {
        NXT_LOG_WARN(Engine, None,
                     "cubemap skybox requested but IBL/skybox shader is unavailable; falling back to procedural");
        effectiveFeatures.skybox = renderer::SkyboxMode::Procedural;
    }

    const bool postProcessShadersPresent = !desc.postProcessVertexShader.empty() &&
                                           !desc.bloomExtractFragmentShader.empty() &&
                                           !desc.bloomBlurFragmentShader.empty() && !desc.tonemapFragmentShader.empty();
    if (effectiveFeatures.postprocess && !postProcessShadersPresent) {
        NXT_LOG_WARN(Engine, None,
                     "postprocess requested but postprocess shaders are unavailable; falling back to off");
        effectiveFeatures.postprocess = false;
    }

    const bool particleVolumeShadersPresent =
        !desc.particleUpdateComputeShader.empty() && !desc.volumeUpdateComputeShader.empty() &&
        !desc.particleRenderVertexShader.empty() && !desc.particleRenderFragmentShader.empty();
    if (effectiveFeatures.compute && !particleVolumeShadersPresent) {
        NXT_LOG_WARN(Engine, None,
                     "compute requested but particle/volume update or render shaders are unavailable; "
                     "falling back to off");
        effectiveFeatures.compute = false;
    }

    // 6-B2: 레이 마칭은 volume_sample(6-B1 검증)·volume_ray_march.frag와
    // postprocess fullscreen vertex 셰이더를 함께 쓴다. 하나라도 없으면
    // 조용히 꺼지는 재현성 문제를 막기 위해 여기서 끄고 경고를 남긴다.
    const bool volumetricShadersPresent = !desc.volumeSampleComputeShader.empty() &&
                                          !desc.volumeRayMarchFragmentShader.empty() &&
                                          !desc.postProcessVertexShader.empty();
    if (effectiveFeatures.volumetric && !volumetricShadersPresent) {
        NXT_LOG_WARN(Engine, None,
                     "volumetric requested but volume sample, ray march, or fullscreen shaders are unavailable; "
                     "falling back to off");
        effectiveFeatures.volumetric = false;
    }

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
    // 4-A4 다중 패스는 swapchain 이미지를 전송 대상으로 써야 하므로 surface가
    // TransferDst를 지원하는 경우에만 켠다. 지원하지 않으면 직접 그리는 경로를
    // 유지하고 그 사실을 경고로 남긴다.
    const bool multipassSupported = swapchain_->supportsTransferDst();
    if (desc.features.multipass && !multipassSupported) {
        NXT_LOG_WARN(Engine, None, "multipass requested but swapchain transfer dst unsupported; direct path kept");
    }
    renderer_ = std::make_unique<renderer::Renderer>(
        *device_, scheduler_, makeRendererDesc(desc, effectiveFeatures, swapchain_->format(), multipassSupported));

    if (effectiveFeatures.ui && (desc.uiBackend != nullptr)) {
        ui::UiBackendDesc uiDesc{};
        uiDesc.displayWidth = window_->width();
        uiDesc.displayHeight = window_->height();
        uiDesc.contentScale = 1.0f;
        uiDesc.baseFontSize = 16.0f;
        uiDesc.fontPath = desc.uiFontPath;
        if (desc.uiBackend->initialize(uiDesc)) {
            uiBackend_ = desc.uiBackend;
            if (!renderer_->setUiFontAtlas(uiBackend_->fontAtlas())) {
                NXT_LOG_WARN(Engine, None, "UI font atlas upload failed; UI pass disabled");
            }
        } else {
            NXT_LOG_WARN(Engine, None, "UI backend initialization failed; UI disabled");
        }
    }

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

    // 프레임 루프 콜백은 Engine 멤버를 참조한다. 프레임 루프는 소멸자에서
    // 가장 먼저 파괴되므로 참조 대상보다 오래 산다.

    // 3-A4: --camera off 비교는 같은 콘텐츠에서 카메라 연산만 빼는 것이다. 생성
    // 시점의 swapchain aspect로 행렬을 한 번 계산해 두고, 프레임 경로는 그 값을
    // 그대로 쓴다. 렌더 결과와 draw call 수는 켠 실행과 같다.
    cameraEnabled_ = desc.features.cameraEnabled;
    features_ = effectiveFeatures;
    gpuCullActive_ = gpuCullSupported;
    cullingEnabled_ = desc.features.culling;

    // 3-B3: 생성 시점에도 실제 swapchain extent로 aspect를 맞춘다. --camera off는
    // 이 값을 캐시하므로 창이 16:9가 아니어도 화면 비율과 투영이 어긋나지 않는다.
    updateCameraAspect();
    skyboxMode_ = effectiveFeatures.skybox;
    gridEnabled_ = desc.features.grid;
    environmentPreset_ = desc.features.environmentPreset;
    gridScale_ = desc.features.gridScale;
    volumeTransferPreset_ = effectiveFeatures.transferPreset;

    // 6-C3: 렌더러 기본 LUT는 blue-red 모델이다. 다른 초기 프리셋은 프레임
    // 예산 업로드로 교체하고, 완료 전까지 blue-red 대체 LUT를 유지한다.
    tfUploadBytesPerFrame_ = (desc.tfUploadBytesPerFrame == 0)
                                 ? renderer::kVolumeTransferLutBytes
                                 : desc.tfUploadBytesPerFrame;
    if (tfUploadBytesPerFrame_ < renderer::kVolumeTransferTexelBytes) {
        tfUploadBytesPerFrame_ = renderer::kVolumeTransferTexelBytes;
    }
    activeTransferModel_ = renderer::transferFunctionPresetModel(renderer::VolumeTransferPreset::BlueRed);
    activeTransferHash_ = renderer::hashTransferFunctionModel(activeTransferModel_);
    activeTransferKey_ = std::string{renderer::transferFunctionPresetKey(renderer::VolumeTransferPreset::BlueRed)};
    if (effectiveFeatures.transferPreset != renderer::VolumeTransferPreset::BlueRed) {
        (void)setTransferFunctionPreset(effectiveFeatures.transferPreset);
    }
    if (dataParametersValid && desc.dataParameters.has_value()) {
        const std::optional<std::string> colormapName =
            parameterString(*desc.dataParameters, assets::dataset::DataParameterId::ColormapPreset);
        if (colormapName.has_value()) {
            const std::optional<renderer::ColormapPreset> colormap =
                renderer::colormapPresetFromName(*colormapName);
            if (colormap.has_value()) {
                renderer::TransferFunctionModel model = pendingTransferFunction_.has_value()
                                                            ? pendingTransferFunction_->model
                                                            : activeTransferModel_;
                if (model.colormap != *colormap) {
                    model.colormap = *colormap;
                    (void)setTransferFunction(model);
                }
            }
        }
    }

    assets::dataset::DataParameterState initialParameters =
        (dataParametersValid && desc.dataParameters.has_value())
            ? *desc.dataParameters
            : makeInitialDataParameterState(effectiveFeatures);
    dataParameterProvider_ = std::make_unique<assets::dataset::DataParameterProvider>(
        std::move(initialParameters),
        [this](assets::dataset::DataParameterId id, const assets::dataset::DataParameterValue& value) {
            return applyDataParameter(id, value);
        });
    NXT_LOG_INFO(Engine, None, "data parameters: {}",
                 assets::dataset::formatDataParameterStateInline(dataParameterProvider_->state()));

    cachedView_ = camera_.view();
    cachedProjection_ = makeProjection(camera_, features_);
    cachedFrustum_ = math::Frustum::fromViewProjection(cachedProjection_ * cachedView_);

    // 3-A5: 입력 컨트롤러는 카메라를 참조한다. 카메라는 frameLoop_보다 먼저
    // 선언되어 있으므로 수명이 안전하다. cameraEnabled=false면 프레임 경로가
    // 캐시된 행렬을 쓰므로 입력을 받아도 화면에 반영되지 않는다.
    if (desc.features.cameraControl && desc.features.cameraEnabled) {
        cameraController_.emplace(camera_, desc.cameraMoveSpeed, desc.cameraLookSensitivity,
                                  renderer::CameraController::kDefaultPanSensitivity);
        NXT_LOG_INFO(Engine, None,
                     "camera input: free-fly enabled (speed={} units/s, sensitivity={} rad/px, "
                     "RMB drag look, MMB drag pan, wheel dolly, RMB+wheel speed)",
                     desc.cameraMoveSpeed, desc.cameraLookSensitivity);
    } else if (desc.features.cameraControl) {
        NXT_LOG_WARN(Engine, None, "camera input ignored: cameraEnabled is false");
    }

    frameLoop_ = FrameLoop::create(
        *device_, *swapchain_,
        [this](rhi::CommandEncoder& encoder, const FrameTarget& target) { return recordFrame(encoder, target); },
        [this](const FrameTarget& target) {
            // 5-C2: 업로드 배치를 제출하고 그래픽스 프레임은 세마포어로 완료를 기다린다.
            const renderer::UploadFrameStats stats = renderer_->flushUploads(target.uploadSemaphore);
            return UploadSubmission{
                .waitSemaphore =
                    (stats.submitted && target.uploadSemaphore.valid()) ? target.uploadSemaphore : rhi::Semaphore{},
                .sample =
                    FrameUploadSample{
                        .cpuNs = stats.cpuNs,
                        .gpuNs = stats.gpuNs,
                        .waitNs = stats.waitNs,
                        .bytes = stats.bytes,
                        .uploads = stats.uploads,
                        .gpuTimed = stats.gpuTimed,
                    },
            };
        },
        [this](const FrameTarget& target) {
            const renderer::ComputeFrameStats stats = renderer_->flushCompute(target.computeSemaphore);
            return ComputeSubmission{
                .waitSemaphore =
                    (stats.submitted && target.computeSemaphore.valid()) ? target.computeSemaphore : rhi::Semaphore{},
                .sample =
                    FrameComputeSample{
                        .active = stats.active,
                        .submitted = stats.submitted,
                        .cpuNs = stats.cpuNs,
                        .gpuNs = stats.gpuNs,
                        .waitNs = stats.waitNs,
                        .dispatches = stats.dispatches,
                        .gpuTimed = stats.gpuTimed,
                    },
            };
        });

    frameLoop_->setProfilerEnabled(desc.features.profiler);
    renderer_->setResourceDeletion(&frameLoop_->deletion());
    NXT_LOG_INFO(Engine, None, "features: {}", describeRenderFeatures(effectiveFeatures));
}

std::uint32_t Engine::recordFrame(rhi::CommandEncoder& encoder, const FrameTarget& target) {
    math::Mat4 view = cachedView_;
    math::Mat4 projection = cachedProjection_;
    math::Frustum cameraFrustum = cachedFrustum_;

    if (cameraEnabled_) {
        NXT_PROFILE_SCOPE("camera");

        // 3-B3: 리사이즈 경로가 이미 갱신했지만, 프레임이 보는
        // swapchain extent를 권위 값으로 삼아 매 프레임 다시 맞춘다.
        // 0 크기면 setAspectFromSize()가 이전 aspect를 유지한다.
        (void)renderer::setAspectFromSize(camera_, target.extent.width, target.extent.height);

        view = camera_.view();
        // 3-B4: --projection off는 원근 행렬을 단위 행렬로 바꿔 뷰 공간
        // 좌표를 그대로 clip 공간으로 보낸다. 컬링 프러스텀도 같은 변환에서
        // 뽑아 on/off가 같은 경로를 쓰게 한다.
        projection = makeProjection(camera_, features_);
        cameraFrustum = math::Frustum::fromViewProjection(projection * view);
    }

    if (!gpuCullActive_) {
        {
            NXT_PROFILE_SCOPE("cull");
            renderer_->cull(world_, cameraFrustum, cullingEnabled_, drawList_);
        }

        if (features_.instancing && !features_.multiIndirect) {
            NXT_PROFILE_SCOPE("batch");
            renderer::buildBatches(drawList_.objects(), batchList_);
        }
    } else {
        drawList_.clear();
    }

    // 카메라 월드 위치 계산 (view 행렬의 역변환 원점)
    const math::Vec3 cameraPos = math::transformPoint(math::inverse(view), math::Vec3{});
    const math::Vec3 rawLightDirection = directionalLight_.direction;
    const math::Vec3 lightDirWorld = (math::lengthSquared(rawLightDirection) > 1.0e-12f)
                                         ? math::normalized(rawLightDirection)
                                         : math::Vec3{0.0f, 1.0f, 0.0f};

    // 방향광 방향을 뷰 공간으로 변환 (transformDirection 사용 - 이동 제외, 회전만)
    math::Vec3 lightDirView = math::transformDirection(view, lightDirWorld);
    lightDirView = math::normalized(lightDirView);

    // 최종 광원 색 = color x intensity (선형 RGB)
    math::Vec3 lightColorFinal = directionalLight_.color * directionalLight_.intensity;
    math::Vec3 ambientFinal = directionalLight_.ambient;

    // features.lighting이 false면 조명 끄기 (ambient만 남김)
    if (!features_.lighting) {
        lightColorFinal = math::Vec3{0.0f, 0.0f, 0.0f};
    }

    return renderer_->record(
        encoder,
        renderer::FrameContext{
            .color = target.color,
            .colorImage = target.colorImage,
            .colorFormat = target.colorFormat,
            .depth = target.depth,
            .depthImage = target.depthImage,
            .depthFormat = target.depthFormat,
            .extent = target.extent,
            .frameIndex = target.frameIndex,
            .frameNumber = target.frameNumber,
            .timestamps = target.timestamps,
            .view = view,
            .projection = projection,
            .environment = {skyboxMode_, gridEnabled_, environmentPreset_, gridScale_},
            .volumeTransfer = volumeTransferPreset_,
            .volumeTransferTexelColor = activeTransferModel_.texelColor,
            .drawList = drawList_.objects(),
            .batchList = (features_.instancing && !features_.multiIndirect) ? &batchList_ : nullptr,
            .lightDirection = lightDirView,
            .lightDirectionWorld = lightDirWorld,
            .lightColor = lightColorFinal,
            .ambient = ambientFinal,
            .cameraPosition = cameraPos,
            .multiDraw = features_.multiDraw,
            .indirect = features_.indirect || gpuCullActive_ || features_.multiIndirect,
            .multiIndirect = features_.multiIndirect,
            .gpuCull = gpuCullActive_,
            .cullingEnabled = cullingEnabled_,
            .worldObjects = gpuCullActive_ ? world_.objects() : std::span<const renderer::SceneProxy>{},
            .uiDrawData = (uiBackend_ != nullptr) ? &uiDrawData_ : nullptr,
        },
        world_);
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

renderer::World& Engine::world() noexcept {
    return world_;
}

renderer::Camera& Engine::camera() noexcept {
    return camera_;
}

const Scene& Engine::scene() const noexcept {
    return scene_;
}

std::optional<std::size_t> Engine::selectedObject() const noexcept {
    return selectedObject_;
}

void Engine::addObject(SceneObject object) {
    if (object.mesh.valid()) {
        NXT_LOG_ERROR(Engine, Scene, "scene object rejected: use requestMesh() when a CPU mesh handle is set");
        return;
    }

    const math::Mat4 model = transformEnabled_ ? object.transform : math::Mat4{};
    const math::Aabb worldBounds = math::transformed(object.localBounds, model);
    const MaterialSnapshot material = assetLoader_->resolveObjectMaterial(object);

    world_.add(makeSceneProxy(object, model, worldBounds, renderer::MeshHandle{}, material));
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

const rhi::DeviceFeatures& Engine::deviceFeatures() const noexcept {
    return device_->features();
}

renderer::MeshHandle Engine::createMesh(const renderer::MeshUploadData& data) {
    return renderer_->createMesh(data);
}

assets::MaterialHandle Engine::createMaterial(assets::MaterialDesc desc) {
    return assetLoader_->createMaterial(std::move(desc));
}

bool Engine::destroyMaterial(assets::MaterialHandle handle) noexcept {
    return assetLoader_->destroyMaterial(handle);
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

assets::dataset::DatasetId Engine::requestDataset(std::string path) {
    return assetLoader_->requestDataset(std::move(path));
}

assets::dataset::DatasetStatus Engine::datasetStatus(assets::dataset::DatasetId id) const noexcept {
    return assetLoader_->datasetStatus(id);
}

assets::dataset::DatasetStatus Engine::latestDatasetStatus() const noexcept {
    return assetLoader_->latestDatasetStatus();
}

const AssetLoader::DatasetTiming& Engine::lastDatasetTiming() const noexcept {
    return assetLoader_->lastDatasetTiming();
}

assets::dataset::DatasetStatus Engine::activeDatasetStatus() const noexcept {
    return assetLoader_->activeDatasetStatus();
}

bool Engine::cancelDataset(assets::dataset::DatasetId id) noexcept {
    return assetLoader_->cancelDataset(id);
}

assets::dataset::DataParameterProvider& Engine::dataParameterProvider() noexcept {
    return *dataParameterProvider_;
}

const assets::dataset::DataParameterProvider& Engine::dataParameterProvider() const noexcept {
    return *dataParameterProvider_;
}

assets::dataset::DataParameterState Engine::dataParameterState() const {
    return dataParameterProvider_->state();
}

assets::dataset::DataParameterError Engine::setDataParameter(assets::dataset::DataParameterId id,
                                                             const assets::dataset::DataParameterValue& value) {
    if (!dataParameterProvider_) {
        return assets::dataset::DataParameterError{
            .code = assets::dataset::DataParameterErrorCode::ApplyRejected,
            .id = id,
        };
    }
    return dataParameterProvider_->write(id, value);
}

assets::dataset::DataParameterError Engine::setDataParameter(std::string_view key,
                                                             const assets::dataset::DataParameterValue& value) {
    if (!dataParameterProvider_) {
        return assets::dataset::DataParameterError{
            .code = assets::dataset::DataParameterErrorCode::ApplyRejected,
            .key = std::string{key},
        };
    }
    return dataParameterProvider_->writeByKey(key, value);
}

assets::dataset::DataParameterError Engine::applyDataParameter(assets::dataset::DataParameterId id,
                                                               const assets::dataset::DataParameterValue& value) {
    const assets::dataset::DataParameterDescriptor* descriptor = assets::dataset::findDataParameterDescriptor(id);
    const auto applyError = [descriptor, id](assets::dataset::DataParameterErrorCode code) {
        return assets::dataset::DataParameterError{
            .code = code,
            .id = id,
            .key = (descriptor != nullptr) ? std::string{descriptor->key} : std::string{},
        };
    };

    switch (id) {
        case assets::dataset::DataParameterId::RayMarchSteps: {
            const auto* steps = std::get_if<std::int64_t>(&value);
            if (steps == nullptr) {
                return applyError(assets::dataset::DataParameterErrorCode::TypeMismatch);
            }
            renderer_->setVolumeRayMarchSteps(static_cast<std::uint32_t>(*steps));
            features_.rayMarchSteps = static_cast<std::uint32_t>(*steps);
            return {};
        }
        case assets::dataset::DataParameterId::TransferFunctionPreset: {
            const auto* name = std::get_if<std::string>(&value);
            if (name == nullptr) {
                return applyError(assets::dataset::DataParameterErrorCode::TypeMismatch);
            }
            const std::optional<renderer::TransferFunctionPreset> preset =
                renderer::transferFunctionPresetFromName(*name);
            if (!preset.has_value()) {
                return applyError(assets::dataset::DataParameterErrorCode::InvalidEnum);
            }
            const renderer::TransferFunctionError error = setTransferFunctionPreset(*preset);
            if (!error.ok()) {
                return applyError(assets::dataset::DataParameterErrorCode::ApplyRejected);
            }
            return {};
        }
        case assets::dataset::DataParameterId::ColormapPreset: {
            const auto* name = std::get_if<std::string>(&value);
            if (name == nullptr) {
                return applyError(assets::dataset::DataParameterErrorCode::TypeMismatch);
            }
            const std::optional<renderer::ColormapPreset> colormap = renderer::colormapPresetFromName(*name);
            if (!colormap.has_value()) {
                return applyError(assets::dataset::DataParameterErrorCode::InvalidEnum);
            }
            renderer::TransferFunctionModel model = transferFunction();
            model.colormap = *colormap;
            const renderer::TransferFunctionError error = setTransferFunction(model);
            if (!error.ok()) {
                return applyError(assets::dataset::DataParameterErrorCode::ApplyRejected);
            }
            return {};
        }
        default:
            // 7-D2/D3/D4가 정규화·해상도 재생성·density/absorption/scattering·클리핑·
            // 샘플링 품질의 렌더러 연결을 확장한다. 6-C5 state는 즉시 반영된다.
            return {};
    }
}

void Engine::syncDataParameter(assets::dataset::DataParameterId id,
                               const assets::dataset::DataParameterValue& value) noexcept {
    if (!dataParameterProvider_) {
        return;
    }
    const assets::dataset::DataParameterError error = dataParameterProvider_->sync(id, value);
    if (!error.ok()) {
        NXT_LOG_DEBUG(Engine, None, "data parameter sync skipped error={} key={}",
                      assets::dataset::toString(error.code), error.key);
    }
}

std::uint64_t Engine::transferFunctionUploadedBytes() const noexcept {
    if (pendingTransferFunction_.has_value()) {
        return pendingTransferFunction_->uploadedBytes;
    }
    return (activeTransferHash_ != 0) ? renderer::kVolumeTransferLutBytes : 0u;
}

std::uint64_t Engine::transferFunctionUploadTotalBytes() const noexcept {
    if (pendingTransferFunction_.has_value()) {
        return pendingTransferFunction_->totalBytes;
    }
    return (activeTransferHash_ != 0) ? renderer::kVolumeTransferLutBytes : 0u;
}

renderer::TransferFunctionError Engine::setTransferFunction(const renderer::TransferFunctionModel& model) {
    std::string key{"custom"};
    std::optional<renderer::TransferFunctionPreset> matchedPreset;
    for (std::uint32_t index = 0; index < renderer::kTransferFunctionPresetCount; ++index) {
        const auto preset = static_cast<renderer::TransferFunctionPreset>(index);
        if (model == renderer::transferFunctionPresetModel(preset)) {
            key = std::string{renderer::transferFunctionPresetKey(preset)};
            matchedPreset = preset;
            break;
        }
    }
    const renderer::TransferFunctionError error = queueTransferFunction(model, std::move(key));
    if (error.ok()) {
        syncDataParameter(assets::dataset::DataParameterId::ColormapPreset,
                          std::string{renderer::colormapPresetName(model.colormap)});
        if (matchedPreset.has_value()) {
            syncDataParameter(assets::dataset::DataParameterId::TransferFunctionPreset,
                              std::string{renderer::volumeTransferPresetName(*matchedPreset)});
        }
    }
    return error;
}

renderer::TransferFunctionError Engine::setTransferFunctionPreset(renderer::TransferFunctionPreset preset) {
    if (static_cast<std::uint32_t>(preset) >= renderer::kTransferFunctionPresetCount) {
        return renderer::TransferFunctionError{.code = renderer::TransferFunctionErrorCode::UnknownPreset};
    }
    const renderer::TransferFunctionError error = queueTransferFunction(
        renderer::transferFunctionPresetModel(preset), std::string{renderer::transferFunctionPresetKey(preset)});
    if (error.ok()) {
        volumeTransferPreset_ = preset;
        syncDataParameter(assets::dataset::DataParameterId::TransferFunctionPreset,
                          std::string{renderer::volumeTransferPresetName(preset)});
        syncDataParameter(assets::dataset::DataParameterId::ColormapPreset,
                          std::string{renderer::colormapPresetName(
                              renderer::transferFunctionPresetModel(preset).colormap)});
    }
    return error;
}

renderer::TransferFunctionError Engine::queueTransferFunction(renderer::TransferFunctionModel model, std::string key) {
    const renderer::TransferFunctionError validation = renderer::validateTransferFunctionModel(model);
    if (!validation.ok()) {
        NXT_LOG_WARN(Engine, None, "volume: tf rejected error={} messageKey={}",
                     renderer::toString(validation.code), validation.messageKey());
        return validation;
    }

    const std::uint64_t hash = renderer::hashTransferFunctionModel(model);
    if (!pendingTransferFunction_.has_value() && (hash == activeTransferHash_) && (model == activeTransferModel_)) {
        return renderer::TransferFunctionError{};
    }

    if (pendingTransferFunction_.has_value() && pendingTransferFunction_->uploadStarted) {
        renderer_->cancelTransferFunctionUpload();
    }

    PendingTransferFunction pending{};
    pending.model = std::move(model);
    pending.hash = hash;
    pending.key = key.empty() ? std::string{"custom"} : std::move(key);
    pending.totalBytes = renderer_->transferFunctionUploadBytes();
    pending.uploadedBytes = 0;
    pending.uploadStarted = false;
    pending.uploadTimer = core::time::Timer{};
    pendingTransferFunction_ = std::move(pending);

    NXT_LOG_INFO(Engine, None, "volume: tf upload queued key={} hash={:016x} lut={} gpuLut={}",
                 pendingTransferFunction_->key, hash, pendingTransferFunction_->model.lutWidth,
                 renderer::kVolumeTransferLutWidth);
    return renderer::TransferFunctionError{};
}

void Engine::pumpTransferFunctionUpload() {
    if (!pendingTransferFunction_.has_value()) {
        return;
    }

    PendingTransferFunction& pending = *pendingTransferFunction_;
    if (!pending.uploadStarted) {
        const std::uint64_t total = renderer_->transferFunctionUploadBytes();
        if ((total == 0u) || !renderer_->beginTransferFunctionUpload(total)) {
            NXT_LOG_ERROR(Engine, None, "volume: tf upload start failed key={} bytes={}", pending.key, total);
            pendingTransferFunction_.reset();
            return;
        }
        pending.totalBytes = total;
        pending.uploadedBytes = 0;
        pending.uploadStarted = true;
        pending.uploadTimer.reset();
        NXT_LOG_INFO(Engine, None,
                     "volume: tf upload start key={} hash={:016x} lut={} gpuLut={} totalBytes={}",
                     pending.key, pending.hash, pending.model.lutWidth, renderer::kVolumeTransferLutWidth, total);
    }

    std::uint64_t budget = std::max(tfUploadBytesPerFrame_, static_cast<std::uint64_t>(renderer::kVolumeTransferTexelBytes));
    while (pending.uploadedBytes < pending.totalBytes) {
        if (budget < renderer::kVolumeTransferTexelBytes) {
            break;
        }
        const std::uint64_t remaining = pending.totalBytes - pending.uploadedBytes;
        const std::uint64_t chunkBudget = std::min(budget, remaining);
        const std::uint64_t texels = chunkBudget / renderer::kVolumeTransferTexelBytes;
        if (texels == 0u) {
            break;
        }

        const std::uint32_t firstIndex =
            static_cast<std::uint32_t>(pending.uploadedBytes / renderer::kVolumeTransferTexelBytes);
        const std::size_t floatCount =
            static_cast<std::size_t>(texels) * renderer::kVolumeTransferChannels;
        pending.scratch.resize(floatCount);
        const renderer::TransferFunctionError generated = renderer::generateTransferFunctionLutRange(
            pending.model, renderer::kVolumeTransferLutWidth, firstIndex, static_cast<std::uint32_t>(texels),
            pending.scratch);
        if (!generated.ok()) {
            NXT_LOG_ERROR(Engine, None, "volume: tf lut generation failed error={} messageKey={}",
                          renderer::toString(generated.code), generated.messageKey());
            renderer_->cancelTransferFunctionUpload();
            pendingTransferFunction_.reset();
            return;
        }

        const renderer::TransferFunctionUploadResult appended =
            renderer_->appendTransferFunctionUpload(std::as_bytes(std::span{pending.scratch}));
        if (!appended.ok || (appended.consumedBytes == 0u)) {
            NXT_LOG_ERROR(Engine, None, "volume: tf upload append failed key={} uploadedBytes={}", pending.key,
                          pending.uploadedBytes);
            renderer_->cancelTransferFunctionUpload();
            pendingTransferFunction_.reset();
            return;
        }

        pending.uploadedBytes += appended.consumedBytes;
        budget -= appended.consumedBytes;

        if (appended.completed) {
            const double uploadMs = nsToMs(pending.uploadTimer.elapsedNs());
            const double requestToReadyMs = nsToMs(pending.requestTimer.elapsedNs());
            const std::uint64_t uploadedBytes = pending.uploadedBytes;
            const std::uint32_t lutWidth = pending.model.lutWidth;
            activeTransferModel_ = pending.model;
            activeTransferHash_ = pending.hash;
            activeTransferKey_ = pending.key;
            const std::string key = activeTransferKey_;
            pendingTransferFunction_.reset();
            syncDataParameter(assets::dataset::DataParameterId::ColormapPreset,
                              std::string{renderer::colormapPresetName(activeTransferModel_.colormap)});
            if (activeTransferKey_.starts_with("nxt.tf.")) {
                const std::string_view presetName(activeTransferKey_.substr(7u));
                if (renderer::transferFunctionPresetFromName(presetName).has_value()) {
                    syncDataParameter(assets::dataset::DataParameterId::TransferFunctionPreset,
                                      std::string{presetName});
                }
            }

            NXT_LOG_INFO(Engine, None,
                         "volume: tf upload complete key={} hash={:016x} lut={} gpuLut={} uploadBytes={} "
                         "upload={:.3f}ms requestToReady={:.3f}ms",
                         key, activeTransferHash_, lutWidth, renderer::kVolumeTransferLutWidth, uploadedBytes,
                         uploadMs, requestToReadyMs);
            return;
        }
    }
}

std::size_t Engine::unloadScene() noexcept {
    // 1. World에서 모든 SceneProxy 제거 (draw 대상에서 제외).
    world_.clear();
    selectedObject_.reset();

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

const DirectionalLight& Engine::directionalLight() const noexcept {
    return directionalLight_;
}

void Engine::setDirectionalLight(const DirectionalLight& light) noexcept {
    directionalLight_ = light;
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

    // 6-C3: 전송 함수 LUT 생성·업로드도 프레임 예산 안에서 진행한다.
    pumpTransferFunctionUpload();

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

    // 4-A5/3-A5: 환경 단축키와 카메라 입력을 렌더 직전에 반영한다.
    const platform::input::InputState inputState = window_->inputState();
    handleFrameInput(inputState);

    if (uiBackend_ != nullptr) {
        ui::UiFrameInput uiInput{};
        uiInput.displayWidth = window_->width();
        uiInput.displayHeight = window_->height();
        uiInput.contentScale = 1.0f;
        uiInput.deltaSeconds = 1.0f / 60.0f;
        const float width = static_cast<float>(std::max(1u, window_->width()));
        const float height = static_cast<float>(std::max(1u, window_->height()));
        uiInput.mouseX = (inputState.mouseNdcX * 0.5f + 0.5f) * width;
        uiInput.mouseY = (0.5f - inputState.mouseNdcY * 0.5f) * height;
        uiInput.mouseDown[0] = inputState.down(platform::input::MouseButton::Left);
        uiInput.mouseDown[1] = inputState.down(platform::input::MouseButton::Right);
        uiInput.mouseDown[2] = inputState.down(platform::input::MouseButton::Middle);
        uiInput.wheelDelta = inputState.wheelDelta;
        uiDrawData_.clear();
        uiBackend_->beginFrame(uiInput);
        uiBackend_->buildDrawData(uiDrawData_);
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
