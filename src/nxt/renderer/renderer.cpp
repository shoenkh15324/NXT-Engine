#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/renderer/passes/shadow/shadow_pass.hpp>
#include <nxt/renderer/renderer.hpp>
#include <nxt/renderer/scene/batch_list.hpp>
#include <nxt/renderer/scene/draw_list.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

/// @brief 텍스처 없는 오브젝트가 쓰는 fallback 슬롯을 채우는 1x1 흰색 RGBA 픽셀이다.
constexpr std::array<std::byte, 4> kWhitePixel{std::byte{0xFF}, std::byte{0xFF}, std::byte{0xFF}, std::byte{0xFF}};

/// @brief bindless=false 경로에서 텍스처 descriptor set을 발급할 수 있는 최대 수이다 (5-A4).
constexpr std::uint32_t kTextureDescriptorCapacity = 256;

[[nodiscard]]
rhi::DescriptorSetLayout createPerTextureLayout(const rhi::Device& device) {
    const std::array<rhi::DescriptorBinding, 1> bindings{{perTextureBaseColorTextureBinding()}};
    return rhi::createDescriptorSetLayout(device, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
}

[[nodiscard]]
rhi::DescriptorPool createPerTexturePool(const rhi::Device& device) {
    return rhi::createDescriptorPool(device,
                                     rhi::DescriptorPoolDesc{.maxSets = kTextureDescriptorCapacity,
                                                             .combinedImageSamplers = kTextureDescriptorCapacity});
}

/**
 * @brief 모든 성분이 0인 행렬을 만든다.
 *
 * math::Mat4의 기본 생성자는 단위 행렬이므로, 그림자가 꺼진 프레임에
 * 광원 행렬을 비활성 상태로 두려면 성분을 직접 0으로 채워야 한다.
 */
[[nodiscard]]
math::Mat4 zeroMatrix() noexcept {
    math::Mat4 matrix{};
    for (std::uint32_t column = 0; column < 4; ++column) {
        for (std::uint32_t row = 0; row < 4; ++row) {
            matrix(row, column) = 0.0f;
        }
    }
    return matrix;
}

/// @brief drawIndirect 지원 여부까지 반영한 간접 경로 활성값이다.
[[nodiscard]]
bool indirectPathEnabled(const rhi::Device& device, const RendererDesc& desc) noexcept {
    return (desc.features.indirect || desc.features.gpuCull || desc.features.multiIndirect) &&
           device.features().drawIndirect;
}

[[nodiscard]]
bool gpuCullPathEnabled(const rhi::Device& device, const RendererDesc& desc) noexcept {
    return desc.features.gpuCull && device.features().supportsGpuCull() && !desc.shaders.indirectCullCompute.empty();
}

[[nodiscard]]
bool multiIndirectPathEnabled(const rhi::Device& device, const RendererDesc& desc, bool bindless) noexcept {
    const bool shadersPresent =
        bindless ? (!desc.shaders.sceneIndirectVertex.empty() && !desc.shaders.sceneIndirectFragment.empty())
                 : (!desc.shaders.perTextureIndirectVertex.empty() && !desc.shaders.perTextureIndirectFragment.empty());
    return desc.features.multiIndirect && device.features().supportsMultiIndirect() &&
           !desc.shaders.indirectCullCompute.empty() && shadersPresent;
}

/// @brief RendererDesc에서 IBLProbe 기술자를 만든다 (5-D3).
[[nodiscard]]
IBLProbeDesc makeIblProbeDesc(const RendererDesc& desc) noexcept {
    return IBLProbeDesc{
        .enabled = desc.ibl.enabled,
        .irradianceSize = desc.ibl.irradianceSize,
        .prefilterSize = desc.ibl.prefilterSize,
        .prefilterMipLevels = desc.ibl.prefilterMipLevels,
        .brdfLutSize = desc.ibl.brdfLutSize,
        .irradianceSamples = desc.ibl.irradianceSamples,
        .prefilterSamples = desc.ibl.prefilterSamples,
        .brdfSamples = desc.ibl.brdfSamples,
        .irradianceShader = desc.shaders.iblIrradianceCompute,
        .prefilterShader = desc.shaders.iblPrefilterCompute,
        .brdfLutShader = desc.shaders.iblBrdfCompute,
    };
}

/// @brief RendererDesc에서 환경 패스 기술자를 만든다.
[[nodiscard]]
EnvironmentPassDesc makeEnvironmentPassDesc(const RendererDesc& desc, rhi::Format offscreenColorFormat,
                                            const rhi::DescriptorSetLayout& skyCubemapLayout) noexcept {
    return EnvironmentPassDesc{
        .colorFormat = desc.target.colorFormat,
        .offscreenColorFormat = offscreenColorFormat,
        .depthFormat = desc.target.depthFormat,
        .skyVertexShader = desc.shaders.skyVertex,
        .skyFragmentShader = desc.shaders.skyFragment,
        .skyCubemapFragmentShader = desc.shaders.skyCubemapFragment,
        .skyCubemapLayout = skyCubemapLayout,
        .gridVertexShader = desc.shaders.gridVertex,
        .gridFragmentShader = desc.shaders.gridFragment,
    };
}

/// @brief RendererDesc에서 그림자 패스 기술자를 만든다.
[[nodiscard]]
ShadowPassDesc makeShadowPassDesc(const RendererDesc& desc) noexcept {
    return ShadowPassDesc{
        .enabled = desc.shadow.enabled,
        .size = desc.shadow.size,
        .vertexShader = desc.shaders.shadowVertex,
        .fragmentShader = desc.shaders.shadowFragment,
        .pcfEnabled = desc.shadow.pcfEnabled,
    };
}

/// @brief 후처리 설정과 셰이더가 모두 준비되어 실제 후처리 패스를 켤 수 있는지 반환한다.
[[nodiscard]]
bool postProcessRequested(const RendererDesc& desc) noexcept {
    return desc.postProcess.enabled && !desc.shaders.postProcessVertex.empty() &&
           !desc.shaders.bloomExtractFragment.empty() && !desc.shaders.bloomBlurFragment.empty() &&
           !desc.shaders.tonemapFragment.empty();
}

/// @brief 씬 중간 색 형식을 정한다. 후처리 on이면 HDR, 아니면 기존 offscreen 형식이다.
[[nodiscard]]
rhi::Format sceneColorFormatFor(const RendererDesc& desc) noexcept {
    return postProcessRequested(desc) ? kHdrColorFormat : offscreenColorFormatFor(desc.target.colorFormat);
}

/// @brief RendererDesc에서 후처리 패스 기술자를 만든다.
[[nodiscard]]
PostProcessPassDesc makePostProcessPassDesc(const RendererDesc& desc) noexcept {
    return PostProcessPassDesc{
        .enabled = postProcessRequested(desc),
        .exposure = desc.postProcess.exposure,
        .colorFormat = desc.target.colorFormat,
        .depthFormat = desc.target.depthFormat,
        .vertexShader = desc.shaders.postProcessVertex,
        .bloomExtractFragmentShader = desc.shaders.bloomExtractFragment,
        .bloomBlurFragmentShader = desc.shaders.bloomBlurFragment,
        .tonemapFragmentShader = desc.shaders.tonemapFragment,
    };
}

/// @brief RendererDesc에서 UI 패스 기술서를 만든다.
[[nodiscard]]
UiPassDesc makeUiPassDesc(const RendererDesc& desc) noexcept {
    return UiPassDesc{
        .enabled = desc.uiEnabled && !desc.shaders.uiVertex.empty() && !desc.shaders.uiFragment.empty(),
        .colorFormat = desc.target.colorFormat,
        .depthFormat = desc.target.depthFormat,
        .vertexShader = desc.shaders.uiVertex,
        .fragmentShader = desc.shaders.uiFragment,
    };
}

/// @brief 입자·볼륨 소비 그래픽스 패스의 셰이더가 모두 준비되었는지 반환한다 (6-A2).
[[nodiscard]]
bool particleRenderShadersPresent(const RendererDesc& desc) noexcept {
    return !desc.shaders.particleRenderVertex.empty() && !desc.shaders.particleRenderFragment.empty();
}

/// @brief RendererDesc에서 입자·볼륨 소비 그래픽스 패스 기술자를 만든다 (6-A2).
[[nodiscard]]
ParticleVolumeRenderPassDesc makeParticleVolumeRenderPassDesc(const RendererDesc& desc,
                                                              rhi::Format offscreenColorFormat) noexcept {
    return ParticleVolumeRenderPassDesc{
        .colorFormat = desc.target.colorFormat,
        .offscreenColorFormat = offscreenColorFormat,
        .depthFormat = desc.target.depthFormat,
        .vertexShader = desc.shaders.particleRenderVertex,
        .fragmentShader = desc.shaders.particleRenderFragment,
    };
}

/// @brief RendererDesc에서 볼륨 레이 마칭 패스 기술자를 만든다 (6-B2).
///        vertex 단계는 postprocess의 fullscreen triangle 셰이더를 그대로 재사용한다.
[[nodiscard]]
VolumetricRayMarchPassDesc makeVolumetricRayMarchPassDesc(const RendererDesc& desc,
                                                          rhi::Format offscreenColorFormat) noexcept {
    return VolumetricRayMarchPassDesc{
        .enabled = desc.features.volumetric,
        .colorFormat = desc.target.colorFormat,
        .offscreenColorFormat = offscreenColorFormat,
        .depthFormat = desc.target.depthFormat,
        .vertexShader = desc.shaders.postProcessVertex,
        .fragmentShader = desc.shaders.volumeRayMarchFragment,
        .rayMarchSteps = desc.features.rayMarchSteps,
    };
}

/// @brief bindless 모드에 맞는 ScenePass 기술자를 만든다.
[[nodiscard]]
ScenePassDesc makeScenePassDesc(const RendererDesc& desc, bool bindless) noexcept {
    return ScenePassDesc{
        .colorFormat = desc.target.colorFormat,
        .offscreenColorFormat = sceneColorFormatFor(desc),
        .depthFormat = desc.target.depthFormat,
        .depthEnabled = desc.target.depthEnabled,
        .vertexShader = bindless ? desc.shaders.sceneVertex : desc.shaders.perTextureVertex,
        .fragmentShader = bindless ? desc.shaders.sceneFragment : desc.shaders.perTextureFragment,
        .instancedVertexShader = bindless ? desc.shaders.sceneInstancedVertex : desc.shaders.perTextureInstancedVertex,
        .indirectVertexShader = bindless ? desc.shaders.sceneIndirectVertex : desc.shaders.perTextureIndirectVertex,
        .indirectFragmentShader =
            bindless ? desc.shaders.sceneIndirectFragment : desc.shaders.perTextureIndirectFragment,
        .bindless = bindless,
    };
}

/// @brief transient 풀의 이미지 생성 함수를 만든다. device는 렌더러보다 오래 산다.
[[nodiscard]]
TransientPool::CreateFunction makeTransientCreateFunction(const rhi::Device& device) {
    return [&device](const TransientPoolKey& key) {
        // 5-D3: 레이어 수 6은 큐브맵으로 만든다. 그 외는 2D 단일 이미지다.
        const bool cubemap = (key.arrayLayers == kIblCubemapFaceCount);
        rhi::ImageAllocation allocation =
            rhi::createImage(device, rhi::ImageDesc{
                                         .extent = key.extent,
                                         .format = key.format,
                                         .usage = key.usage,
                                         .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                         .mipLevels = key.mipLevels,
                                         .arrayLayers = key.arrayLayers,
                                         .cubemap = cubemap,
                                     });
        rhi::ImageView view = rhi::createImageView(device, rhi::ImageViewDesc{
                                                               .image = allocation.image,
                                                               .format = key.format,
                                                               .baseMipLevel = 0,
                                                               .mipLevelCount = key.mipLevels,
                                                               .baseArrayLayer = 0,
                                                               .arrayLayerCount = key.arrayLayers,
                                                               .cubemap = cubemap,
                                                           });
        return TransientAllocation{.allocation = allocation, .view = view};
    };
}

/// @brief transient 풀의 이미지 해제 함수를 만든다. device는 렌더러보다 오래 산다.
[[nodiscard]]
TransientPool::DestroyFunction makeTransientDestroyFunction(const rhi::Device& device) {
    return [&device](TransientAllocation& allocation) {
        if (allocation.view.valid()) {
            rhi::destroyImageView(device, allocation.view);
            allocation.view = {};
        }
        if (allocation.allocation.image.valid()) {
            rhi::destroyImage(device, allocation.allocation);
            allocation.allocation = {};
        }
    };
}

} // namespace

Renderer::Renderer(const rhi::Device& device, jobs::Scheduler& scheduler, const RendererDesc& desc)
    : scheduler_(scheduler),
      device_(device),
      bindless_(desc.features.bindless),
      sceneColorFormat_(sceneColorFormatFor(desc)),
      offscreen_(desc.target.offscreenEnabled),
      indirectPath_(device, indirectPathEnabled(device, desc)),
      indirectGpuWriter_(device, indirectPathEnabled(device, desc), gpuCullPathEnabled(device, desc),
                         multiIndirectPathEnabled(device, desc, desc.features.bindless), desc.features.indirectVerify,
                         desc.shaders.indirectCompute, desc.shaders.indirectCullCompute),
      bindlessHeap_(desc.features.bindless ? makeBindlessArrayHeapDesc() : BindlessHeapDesc{}),
      baseColorSampler_(rhi::createSampler(device, baseColorSamplerDesc())),
      perTextureSetLayout_(desc.features.bindless ? rhi::DescriptorSetLayout{} : createPerTextureLayout(device)),
      perTexturePool_(desc.features.bindless ? rhi::DescriptorPool{} : createPerTexturePool(device)),
      iblProbe_(device, makeIblProbeDesc(desc)),
      postProcessPass_(device, makePostProcessPassDesc(desc)),
      uiPass_(device, makeUiPassDesc(desc)),
      envPass_(device, makeEnvironmentPassDesc(desc, sceneColorFormat_, iblProbe_.skyCubemapLayout())),
      shadowPass_(device, makeShadowPassDesc(desc)),
      computePass_(device, desc.shaders.postProcessCompute),
      particleVolumePass_(device, scheduler, desc.features.compute && particleRenderShadersPresent(desc),
                          desc.features.particleCount, desc.shaders.particleUpdateCompute,
                          desc.shaders.volumeUpdateCompute),
      particleVolumeRenderPass_(device, makeParticleVolumeRenderPassDesc(desc, sceneColorFormat_), particleVolumePass_),
      volumeTexture_(device, desc.shaders.volumeSampleCompute, desc.features.volumeSize),
      volumeTransferFunction_(device),
      volumetricRayMarchPass_(device, makeVolumetricRayMarchPassDesc(desc, sceneColorFormat_), volumeTexture_,
                              volumeTransferFunction_),
      instanceUploader_(device),
      transientPool_(makeTransientCreateFunction(device), makeTransientDestroyFunction(device)),
      uploadQueue_(device,
                   makeUploadQueueDesc(device.features(), desc.features.transferQueue, desc.features.asyncCompute)),
      computeQueue_(device, makeComputeQueueDesc(device.features(), desc.features.asyncCompute)),
      uploader_(device, UploadLimits{}, &uploadQueue_) {
    createTextureUploadPath(desc);
    createWhiteTexture();
    logStartupState(desc);

    // 4-C2: ScenePass pipeline layout이 그림자 set 2 layout을 참조하므로 먼저 만든다.
    createShadowDescriptors();
    reserveFrameResources(desc);
    createScenePass(desc);
}

void Renderer::createTextureUploadPath(const RendererDesc& desc) {
    if (bindless_) {
        bindlessMaterialSet_ = std::make_unique<BindlessMaterialSet>(device_, bindlessHeap_, baseColorSampler_);
        textureUploader_ =
            std::make_unique<TextureUploader>(device_, *bindlessMaterialSet_, TextureUploadLimits{}, &uploadQueue_);
        textures_.setBindlessHeap(&bindlessHeap_);
    } else {
        textureUploader_ = std::make_unique<TextureUploader>(device_, perTextureSetLayout_, perTexturePool_,
                                                             baseColorSampler_, TextureUploadLimits{}, &uploadQueue_);
        textures_.setDescriptorPool(&perTexturePool_);
    }
    (void)desc;
}

void Renderer::logStartupState(const RendererDesc& desc) {
    // 5-A2: 고정 배열 힙의 시작 상태를 로그에 남긴다.
    const BindlessHeapStats bindlessStats = bindlessHeap_.stats();
    NXT_LOG_INFO(Renderer, None,
                 "bindless heap: enabled={} capacity={} sampledImages={} materialSlots={} allocated={} "
                 "reallocations={} memoryBytes={}",
                 bindlessStats.enabled, bindlessStats.totalCapacity,
                 bindlessStats.types[bindlessTypeIndex(BindlessDescriptorType::SampledImage)].capacity,
                 bindlessStats.types[bindlessTypeIndex(BindlessDescriptorType::UniformBuffer)].capacity,
                 bindlessStats.totalAllocated, bindlessStats.reallocationCount, bindlessStats.memoryBytes);

    // 5-B1/5-B2: 간접 버퍼 계약과 GPU 업로더의 시작 상태를 로그에 남긴다.
    indirectPath_.logStartup();
    if (desc.features.indirect && !device_.features().drawIndirect) {
        NXT_LOG_WARN(Renderer, None, "indirect requested but drawIndirect unsupported; per-object path kept");
    }
    if (desc.features.gpuCull && !gpuCullPathEnabled(device_, desc)) {
        NXT_LOG_WARN(Renderer, None,
                     "gpu cull requested but drawIndirectCount/cull shader unsupported; falling back to CPU path");
    }
    NXT_LOG_INFO(Renderer, None, "gpu cull: requested={} active={} verify={}", desc.features.gpuCull ? "on" : "off",
                 indirectGpuWriter_.gpuCull() ? "on" : "off", desc.features.indirectVerify ? "on" : "off");
    if (desc.features.multiIndirect && !multiIndirectPathEnabled(device_, desc, desc.features.bindless)) {
        NXT_LOG_WARN(Renderer, None,
                     "multi indirect requested but drawIndirectCount/shaderDrawParameters/shaders are unavailable; "
                     "falling back to 5-B path");
    }
    NXT_LOG_INFO(Renderer, None, "multi indirect: requested={} active={}", desc.features.multiIndirect ? "on" : "off",
                 indirectGpuWriter_.multiIndirect() ? "on" : "off");

    NXT_LOG_INFO(Renderer, None, "upload queue role: {} slots={}", uploadQueueRoleName(uploadQueue_.role()),
                 kUploadQueueSlots);
    NXT_LOG_INFO(Renderer, None, "compute queue role: {} computePass={} slots={}",
                 computeQueueRoleName(computeQueue_.role()), computePass_.enabled() ? "on" : "off", kComputeQueueSlots);
    // 5-D3: 시작 시점에는 CPU 생성·동기 업로드가 없다. 첫 프레임 그래프의 GPU IBL
    // 패스가 1회 기록하므로 여기서 로그가 즉시 지나간다.
    NXT_LOG_INFO(Renderer, None, "ibl: enabled={} ready={} gpuBytes={} maxLod={:.1f}",
                 iblProbe_.enabled() ? "on" : "off", iblProbe_.ready() ? "gpu-pass" : "off", iblProbe_.gpuBytes(),
                 iblProbe_.maxPrefilterLod());
    if (desc.postProcess.enabled && !postProcessPass_.enabled()) {
        NXT_LOG_WARN(Renderer, None,
                     "postprocess requested but postprocess shaders are unavailable; postprocess disabled");
    }
    NXT_LOG_INFO(Renderer, None, "postprocess: enabled={} exposure={:.2f}", postProcessPass_.enabled() ? "on" : "off",
                 postProcessPass_.exposure());
    if (!volumeTexture_.enabled()) {
        NXT_LOG_WARN(Renderer, Texture, "volume texture disabled: volume sample shader is unavailable");
    }
    const std::uint32_t volumeSize = volumeTexture_.size();
    NXT_LOG_INFO(Renderer, Texture,
                 "volume texture: enabled={} size={}x{}x{} format=rgba32f channels=rgba(density,color) gpuBytes={} "
                 "filter=linear wrap=clampToEdge validation=matched={}/{} mismatched={} maxDelta={:.6f}",
                 volumeTexture_.enabled() ? "on" : "off", volumeSize, volumeSize, volumeSize,
                 volumeTexture_.gpuBytes(), volumeTexture_.validationMatches(), kVolumeSampleProbeCount,
                 volumeTexture_.validationMismatches(), volumeTexture_.validationMaxDelta());

    // 6-C3: GPU LUT는 현재 활성 tf 모델 한 행(256×1)을 담는다. 런타임 변경은
    // Engine이 프레임 예산만큼 LUT를 다시 올려 원자적으로 교체한다.
    NXT_LOG_INFO(Renderer, Texture,
                 "volume transfer function: presets={} lut={}x1 format=rgba32f channels=rgba(color,opacity) "
                 "gpuBytes={} filter=linear wrap=clampToEdge default=blue-red hash={:016x}",
                 kTransferFunctionPresetCount, kVolumeTransferLutWidth, volumeTransferFunction_.gpuBytes(),
                 hashTransferFunctionPreset(TransferFunctionPreset::BlueRed));

    // 6-B2: 레이 마칭 패스의 최종 상태를 남긴다. 셰이더·볼륨이 준비되지 않아
    // 스스로 꺼진 경우를 기능 요청과 비교해 보이게 한다.
    if (desc.features.volumetric && !volumetricRayMarchPass_.enabled()) {
        NXT_LOG_WARN(Renderer, Passes,
                     "volumetric ray march requested but volume texture or shaders are unavailable; pass disabled");
    }
    NXT_LOG_INFO(Renderer, Passes, "volumetric ray march: enabled={} steps={}",
                 volumetricRayMarchPass_.enabled() ? "on" : "off", volumetricRayMarchPass_.rayMarchSteps());
}

void Renderer::reserveFrameResources(const RendererDesc& desc) {
    // dzn에서 렌더 루프 중 인스턴스 버퍼 할당이 장치 손실을 부르는 문제를 피한다.
    if (desc.features.instancingEnabled) {
        instanceUploader_.reserveAll(kInstanceUploadInitialCapacity);
    }
}

bool Renderer::setUiFontAtlas(const ui::UiFontAtlas& atlas) {
    return uiPass_.setFontAtlas(atlas);
}

void Renderer::createScenePass(const RendererDesc& desc) {
    const rhi::DescriptorSetLayout& textureLayout = bindless_ ? bindlessMaterialSet_->layout() : perTextureSetLayout_;
    pass_ = std::make_unique<ScenePass>(device_, makeScenePassDesc(desc, bindless_), textureLayout, shadowParamsLayout_,
                                        computePass_.sampledLayout(), indirectGpuWriter_.objectRecordLayout(),
                                        iblProbe_.sceneLayout());
}

Renderer::~Renderer() {
    // Engine이 프레임 루프를 먼저 파괴하며 fence와 waitIdle을 마친 뒤에 부른다.
    const MeshRegistryStats meshStats = meshes_.stats();
    meshes_.clear(device_);

    const TextureRegistryStats textureStats = textures_.stats();
    textures_.clear(device_);

    // clear()가 모든 GPU 자원을 파괴했는지 확인한다. 0이 아니면 소유자가 남은 것이다.
    NXT_ASSERT(meshes_.stats().count == 0);
    NXT_ASSERT(meshes_.stats().gpuBytes == 0);
    NXT_ASSERT(textures_.stats().count == 0);
    NXT_ASSERT(textures_.stats().reserved == 0);
    NXT_ASSERT(textures_.stats().gpuBytes == 0);

    const BindlessHeapStats bindlessStats = bindlessHeap_.stats();
    bindlessHeap_.clear();
    NXT_LOG_INFO(Renderer, None, "bindless heap cleared: allocated={} peak={}", bindlessStats.totalAllocated,
                 bindlessStats.peakAllocated);

    // 5-B2: 간접 GPU 버퍼와 CPU 슬롯 스토리지를 해제한다.
    indirectPath_.destroy();

    NXT_LOG_INFO(Renderer, Mesh, "gpu meshes cleared: count={} bytes={}", meshStats.count, meshStats.gpuBytes);
    NXT_LOG_INFO(Renderer, Texture, "gpu textures cleared: count={} reserved={} bytes={}", textureStats.count,
                 textureStats.reserved, textureStats.gpuBytes);

    // 인스턴스 슬롯 버퍼를 해제한다. 프레임 루프가 waitIdle을 마친 뒤다.
    const InstanceUploadStats instanceUploadStats = instanceUploader_.stats();
    instanceUploader_.destroy();
    NXT_LOG_INFO(Renderer, Passes, "instance upload buffers cleared: buffers={} bytes={} allocations={}",
                 instanceUploadStats.bufferCount, instanceUploadStats.allocatedBytes,
                 instanceUploadStats.allocationCount);

    // 5-C2: 남은 업로드 staging·command buffer·fence·query pool을 해제한다.
    uploadQueue_.destroy();
    computeQueue_.destroy();

    // 파이프라인의 pipeline layout이 set 1 layout을 참조한다.
    // layout을 버리기 전에 파이프라인을 먼저 해제한다.
    shadowPass_.destroy();
    if (pass_) {
        pass_->destroy();
    }
    envPass_.destroy();
    postProcessPass_.destroy();
    uiPass_.destroy();
    // ScenePass·EnvironmentPass pipeline이 IBL set layout을 참조하므로 패스 뒤에 정리한다.
    iblProbe_.destroy();
    // ScenePass pipeline layout이 writer의 오브젝트 레코드 layout을 참조하므로
    // 파이프라인을 해제한 뒤 writer 자원을 정리한다.
    indirectGpuWriter_.destroy();
    computePass_.destroy();
    particleVolumeRenderPass_.destroy();
    particleVolumePass_.destroy();
    // 레이 마칭 패스의 descriptor set이 볼륨·전송 함수 뷰를 참조하므로
    // volumeTexture_·volumeTransferFunction_보다 먼저 정리한다.
    volumetricRayMarchPass_.destroy();
    volumeTransferFunction_.destroy();
    const std::uint64_t volumeTextureBytes = volumeTexture_.gpuBytes();
    volumeTexture_.destroy();
    NXT_LOG_INFO(Renderer, Texture, "gpu volume texture cleared: bytes={}", volumeTextureBytes);
    transientPool_.destroyAll();

    textureUploader_.reset();
    bindlessMaterialSet_.reset();

    // bindless=false 경로의 per-texture descriptor pool/layout을 정리한다.
    if (perTexturePool_.valid()) {
        rhi::destroyDescriptorPool(device_, perTexturePool_);
        perTexturePool_ = {};
    }
    if (perTextureSetLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, perTextureSetLayout_);
        perTextureSetLayout_ = {};
    }

    if (baseColorSampler_.valid()) {
        rhi::destroySampler(device_, baseColorSampler_);
        baseColorSampler_ = {};
    }

    // 4-C2: 그림자 샘플링 descriptor 정리 (pipeline이 set layout을 참조하므로 pass_ 이후)
    if (shadowParamsPool_.valid()) {
        rhi::destroyDescriptorPool(device_, shadowParamsPool_);
        shadowParamsPool_ = {};
    }
    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        if (shadowParamsMapped_[slot] != nullptr) {
            rhi::unmapMemory(device_, shadowParamsBuffers_[slot].memory);
            shadowParamsMapped_[slot] = nullptr;
        }
        if (shadowParamsBuffers_[slot].buffer.valid()) {
            rhi::destroyBuffer(device_, shadowParamsBuffers_[slot]);
        }
        shadowParamsBuffers_[slot] = {};
    }
    if (shadowParamsLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, shadowParamsLayout_);
        shadowParamsLayout_ = {};
    }
    if (fallbackSampler_.valid()) {
        rhi::destroySampler(device_, fallbackSampler_);
        fallbackSampler_ = {};
    }
    if (fallbackDepthView_.valid()) {
        rhi::destroyImageView(device_, fallbackDepthView_);
        fallbackDepthView_ = {};
    }
    if (fallbackDepthImage_.image.valid()) {
        rhi::destroyImage(device_, fallbackDepthImage_);
        fallbackDepthImage_ = {};
    }
}

void Renderer::createShadowDescriptors() {
    // set 2는 ShadowParams uniform과 그림자 맵 비교 샘플러 두 binding을 쓴다.
    const std::array<rhi::DescriptorBinding, 2> shadowBindings{{
        rhi::DescriptorBinding{
            .binding = kShadowParamsBinding,
            .type = rhi::DescriptorType::UniformBuffer,
            .stage = rhi::ShaderStage::Fragment,
        },
        rhi::DescriptorBinding{
            .binding = kShadowMapBinding,
            .type = rhi::DescriptorType::CombinedImageSampler,
            .stage = rhi::ShaderStage::Fragment,
        },
    }};
    shadowParamsLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = shadowBindings});
    shadowParamsPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = static_cast<std::uint32_t>(kFrameUniformSlots),
                                         .combinedImageSamplers = static_cast<std::uint32_t>(kFrameUniformSlots),
                                         .uniformBuffers = static_cast<std::uint32_t>(kFrameUniformSlots)});

    // 그림자 패스가 꺼져 있으면 샘플링 binding을 채울 fallback 깊이 이미지를 만든다.
    rhi::ImageView mapView{};
    rhi::Sampler mapSampler{};
    if (shadowPass_.valid()) {
        mapView = shadowPass_.samplerView();
        mapSampler = shadowPass_.sampler();
    } else {
        fallbackDepthImage_ = rhi::createImage(device_, rhi::ImageDesc{
                                                            .extent = {1, 1},
                                                            .format = kShadowMapFormat,
                                                            .usage = rhi::ImageUsage::Sampled,
                                                            .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                                            .mipLevels = 1,
                                                        });
        fallbackDepthView_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                               .image = fallbackDepthImage_.image,
                                                               .format = kShadowMapFormat,
                                                               .baseMipLevel = 0,
                                                               .mipLevelCount = 1,
                                                               .aspect = rhi::ImageAspect::Depth,
                                                           });
        fallbackSampler_ = rhi::createSampler(device_, shadowSamplerDesc());
        mapView = fallbackDepthView_;
        mapSampler = fallbackSampler_;
    }

    const bool shadowActive = shadowPass_.valid();
    const float inverseShadowSize = 1.0f / static_cast<float>(shadowActive ? shadowPass_.size() : 1u);
    ShadowParams initialParams{};
    initialParams.lightViewProjection = zeroMatrix();
    initialParams.shadowTexelSize = math::Vec4{inverseShadowSize, inverseShadowSize, 0.0f, 0.0f};
    initialParams.biasParams = math::Vec4{kShadowDepthBiasConstantFactor, kShadowDepthBiasSlopeFactor,
                                          kShadowDepthBiasClamp, kShadowNormalOffsetScale};
    initialParams.pcfParams =
        math::Vec4{shadowActive && shadowPass_.pcfEnabled() ? 1.0f : 0.0f, 9.0f, shadowActive ? 1.0f : 0.0f, 0.0f};

    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        shadowParamsBuffers_[slot] = rhi::createBuffer(device_, rhi::BufferDesc{
                                                                    .size = kShadowParamsSize,
                                                                    .usage = rhi::BufferUsage::Uniform,
                                                                });
        shadowParamsMapped_[slot] = rhi::mapMemory(device_, shadowParamsBuffers_[slot].memory, 0, kShadowParamsSize);
        shadowParamsSets_[slot] = rhi::allocateDescriptorSet(device_, shadowParamsPool_, shadowParamsLayout_);
        std::memcpy(shadowParamsMapped_[slot], &initialParams, kShadowParamsSize);
        rhi::updateUniformBuffer(device_, shadowParamsSets_[slot], kShadowParamsBinding,
                                 shadowParamsBuffers_[slot].buffer, 0, kShadowParamsSize);
        rhi::updateCombinedImageSampler(device_, shadowParamsSets_[slot], kShadowMapBinding, mapView, mapSampler);
    }
}

void Renderer::cull(const World& world, const math::Frustum& frustum, bool cullingEnabled, DrawList& output) {
    // 청크 나누기 · 제출 · 대기 · 합치기는 draw_list가 맡는다. Renderer는 청크 슬롯을
    // 프레임 사이에 들고 있는 것만 책임진다.
    buildDrawList(world, frustum, cullingEnabled, scheduler_, chunkLists_, output);
}

MeshHandle Renderer::createMesh(const MeshUploadData& data) {
    std::optional<GpuMesh> uploaded = uploader_.upload(data);
    if (!uploaded) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh upload failed: bytes={} stride={}", data.vertices.size(),
                      data.vertexStride);
        return {};
    }

    MeshDrawRange draw{};
    if (uploaded->indexed()) {
        draw.indexCount = uploaded->indexCount;
    } else {
        draw.vertexCount = uploaded->vertexCount;
    }

    const MeshHandle handle = meshes_.add(device_, std::move(*uploaded), draw);
    if (!handle.valid()) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh registry is full");
        return {};
    }

    const GpuMeshEntry* entry = meshes_.find(handle);
    NXT_LOG_INFO(Renderer, Mesh, "gpu mesh ready: handle={} vertices={} indices={} indexed={}", handle.index(),
                 entry->mesh.vertexCount, entry->mesh.indexCount, draw.indexed());
    return handle;
}

void Renderer::destroyMesh(MeshHandle handle) noexcept {
    meshes_.remove(device_, handle);
}

TextureHandle Renderer::createTexture(const TextureUploadData& data) {
    std::optional<GpuTexture> uploaded = textureUploader_->upload(data);
    if (!uploaded) {
        NXT_LOG_ERROR(Renderer, Texture, "texture upload failed: size={}x{} format={}", data.width, data.height,
                      static_cast<int>(data.format));
        return {};
    }

    const TextureHandle handle = textures_.add(device_, std::move(*uploaded));
    if (!handle.valid()) {
        NXT_LOG_ERROR(Renderer, Texture, "texture registry is full");
        return {};
    }

    const GpuTexture* texture = textures_.find(handle);
    NXT_LOG_INFO(Renderer, Texture,
                 "gpu texture ready: handle={} size={}x{} mips={} bytes={} bindlessIndex={} set={:#x}", handle.index(),
                 texture->width, texture->height, texture->mipLevels, texture->gpuBytes, texture->bindlessIndex,
                 texture->descriptorSet.value());
    return handle;
}

TextureHandle Renderer::reserveTexture() {
    return textures_.reserve();
}

bool Renderer::fillTexture(TextureHandle handle, const TextureUploadData& data) {
    std::optional<GpuTexture> uploaded = textureUploader_->upload(data);
    if (!uploaded) {
        NXT_LOG_ERROR(Renderer, Texture, "texture upload failed: handle={} size={}x{} format={}", handle.index(),
                      data.width, data.height, static_cast<int>(data.format));
        (void)textures_.remove(device_, handle);
        return false;
    }

    if (!textures_.fill(device_, handle, std::move(*uploaded))) {
        NXT_LOG_ERROR(Renderer, Texture, "texture fill failed: handle={}", handle.index());
        (void)textures_.remove(device_, handle);
        return false;
    }

    const GpuTexture* texture = textures_.find(handle);
    NXT_LOG_INFO(Renderer, Texture,
                 "gpu texture ready: handle={} size={}x{} mips={} bytes={} bindlessIndex={} set={:#x}", handle.index(),
                 texture->width, texture->height, texture->mipLevels, texture->gpuBytes, texture->bindlessIndex,
                 texture->descriptorSet.value());
    return true;
}

void Renderer::destroyTexture(TextureHandle handle) noexcept {
    textures_.remove(device_, handle);
}

std::uint64_t Renderer::volumeUploadBytes() const noexcept {
    return volumeTexture_.enabled() ? volumeTexture_.gpuBytes() : 0u;
}

std::uint32_t Renderer::volumeTextureSize() const noexcept {
    return volumeTexture_.size();
}

bool Renderer::beginVolumeUpload(std::uint64_t totalBytes) {
    return volumeTexture_.beginUpload(totalBytes);
}

VolumeUploadResult Renderer::appendVolumeUpload(std::span<const std::byte> bytes) {
    VolumeUploadResult result{};
    if (!volumeTexture_.appendUpload(bytes)) {
        return result;
    }
    result.ok = true;
    result.consumedBytes = static_cast<std::uint64_t>(bytes.size());
    if (!volumeTexture_.uploadComplete()) {
        return result;
    }
    core::time::Timer commitTimer;
    const bool committed = volumeTexture_.commitUpload();
    result.commitNs = commitTimer.elapsedNs();
    if (!committed) {
        result.ok = false;
        return result;
    }
    volumetricRayMarchPass_.rebindVolume(volumeTexture_.view(), volumeTexture_.sampler());
    result.completed = true;
    return result;
}

void Renderer::cancelVolumeUpload() noexcept {
    volumeTexture_.cancelUpload();
}

void Renderer::setVolumeRayMarchSteps(std::uint32_t steps) noexcept {
    const std::uint32_t clamped = std::clamp(steps, kMinRayMarchSteps, kMaxRayMarchSteps);
    if (volumetricRayMarchPass_.rayMarchSteps() == clamped) {
        return;
    }
    volumetricRayMarchPass_.setRayMarchSteps(clamped);
    NXT_LOG_INFO(Renderer, Passes, "volumetric ray march steps updated: steps={}", clamped);
}

std::uint64_t Renderer::transferFunctionUploadBytes() const noexcept {
    return volumeTransferFunction_.memoryBytesFor();
}

bool Renderer::beginTransferFunctionUpload(std::uint64_t totalBytes) {
    return volumeTransferFunction_.beginUpload(totalBytes);
}

TransferFunctionUploadResult Renderer::appendTransferFunctionUpload(std::span<const std::byte> bytes) {
    TransferFunctionUploadResult result{};
    if (!volumeTransferFunction_.appendUpload(bytes)) {
        return result;
    }
    result.ok = true;
    result.consumedBytes = static_cast<std::uint64_t>(bytes.size());
    if (!volumeTransferFunction_.uploadComplete()) {
        return result;
    }
    if (!volumeTransferFunction_.commitUpload()) {
        result.ok = false;
        return result;
    }
    result.completed = true;
    return result;
}

void Renderer::cancelTransferFunctionUpload() noexcept {
    volumeTransferFunction_.cancelUpload();
}

void Renderer::destroyMeshDeferred(MeshHandle handle, std::optional<std::uint32_t> frameIndex) noexcept {
    if (!deletion_ || !frameIndex) {
        meshes_.remove(device_, handle);
        return;
    }

    std::optional<GpuMesh> detached = meshes_.detach(handle);
    if (!detached) {
        return;
    }

    auto mesh = std::make_shared<GpuMesh>(std::move(*detached));
    deletion_->deferDestroy(*frameIndex, [mesh](const rhi::Device& device) { mesh->destroy(device); });
}

void Renderer::destroyTextureDeferred(TextureHandle handle, std::optional<std::uint32_t> frameIndex) noexcept {
    if (!deletion_ || !frameIndex) {
        textures_.remove(device_, handle);
        return;
    }

    std::optional<GpuTexture> detached = textures_.detach(handle);
    if (!detached) {
        return;
    }

    const std::uint32_t index = detached->bindlessIndex;
    const rhi::DescriptorPool pool = perTexturePool_;
    auto texture = std::make_shared<GpuTexture>(std::move(*detached));
    BindlessHeap* heap = &bindlessHeap_;
    deletion_->deferDestroy(*frameIndex, [texture, index, heap, pool](const rhi::Device& device) {
        texture->destroy(device, pool);
        if ((heap != nullptr) && (index != kInvalidBindlessIndex)) {
            (void)heap->free(BindlessDescriptorType::SampledImage, index);
        }
    });
}

void Renderer::createWhiteTexture() {
    std::optional<GpuTexture> uploaded = textureUploader_->upload(TextureUploadData{
        .pixels = kWhitePixel,
        .width = 1,
        .height = 1,
        .format = kBaseColorTextureFormat,
    });
    NXT_ASSERT_MSG(uploaded.has_value(), "1x1 흰색 텍스처를 만들지 못했다.");

    const rhi::ImageView fallbackView = uploaded->view;
    const std::uint32_t fallbackIndex = uploaded->bindlessIndex;
    whiteTexture_ = textures_.add(device_, std::move(*uploaded));
    NXT_ASSERT_MSG(whiteTexture_.valid(), "1x1 흰색 텍스처를 레지스트리에 등록하지 못했다.");
    if (bindless_) {
        NXT_ASSERT_MSG(bindlessMaterialSet_ != nullptr, "bindless 재질 세트가 없다.");
        bindlessMaterialSet_->initializeFallbackTexture(fallbackView, fallbackIndex);
    }
}

ScenePassResources Renderer::makeScenePassResources(std::size_t frameSlot, const FrameContext& context) const {
    rhi::DescriptorSet fallbackSet{};
    if (!bindless_) {
        const GpuTexture* fallback = textures_.find(whiteTexture_);
        NXT_ASSERT_MSG((fallback != nullptr) && fallback->descriptorSet.valid(),
                       "per-texture fallback descriptor set이 없다.");
        fallbackSet = fallback->descriptorSet;
    }
    const bool multiIndirectReady = indirectGpuWriter_.multiIndirect() && indirectGpuWriter_.ready();
    const bool gpuCullReady = !multiIndirectReady && indirectGpuWriter_.gpuCull() && indirectGpuWriter_.ready();
    const bool gpuPathActive = indirectGpuWriter_.gpuCull() || indirectGpuWriter_.multiIndirect();
    const bool indirectWriterReady = !gpuPathActive && indirectGpuWriter_.ready();
    return ScenePassResources{
        .meshes = meshes_,
        .textures = textures_,
        .materials = bindlessMaterialSet_.get(),
        .fallbackTextureSet = fallbackSet,
        .shadowParamsSet = shadowParamsSets_[frameSlot],
        .instanceUpload = lastInstanceUpload_,
        .indirectReady = gpuPathActive ? false : (indirectWriterReady || indirectPath_.ready()),
        .indirectDraw = indirectWriterReady ? indirectGpuWriter_.drawView()
                                            : (gpuPathActive ? IndirectGpuView{} : indirectPath_.drawView()),
        .indirectIndexedDraw = indirectWriterReady
                                   ? indirectGpuWriter_.indexedDrawView()
                                   : (gpuPathActive ? IndirectGpuView{} : indirectPath_.indexedDrawView()),
        .postProcessSet = computePass_.sampledSet(static_cast<std::uint32_t>(frameSlot)),
        .gpuCullReady = gpuCullReady,
        .gpuCullObjects = gpuCullReady ? context.worldObjects : std::span<const SceneProxy>{},
        .sourcePlainDraw = gpuCullReady ? indirectGpuWriter_.sourcePlainView() : IndirectGpuView{},
        .sourceIndexedDraw = gpuCullReady ? indirectGpuWriter_.sourceIndexedView() : IndirectGpuView{},
        .multiIndirectReady = multiIndirectReady,
        .multiSegments =
            multiIndirectReady ? indirectGpuWriter_.multiSegments() : std::span<const IndirectMultiDrawSegment>{},
        .multiPlainDraw = multiIndirectReady ? indirectGpuWriter_.multiPlainView() : IndirectGpuView{},
        .multiIndexedDraw = multiIndirectReady ? indirectGpuWriter_.multiIndexedView() : IndirectGpuView{},
        .multiCountBuffer = multiIndirectReady ? indirectGpuWriter_.multiCountBuffer() : rhi::Buffer{},
        .objectRecordSet = multiIndirectReady ? indirectGpuWriter_.multiRecordSet() : rhi::DescriptorSet{},
        .iblSet = iblProbe_.ready() ? iblProbe_.sceneSet() : rhi::DescriptorSet{},
        .iblMaxLod = iblProbe_.maxPrefilterLod(),
    };
}

UploadFrameStats Renderer::flushUploads(const rhi::Semaphore& signalSemaphore) {
    UploadFrameStats stats = uploadQueue_.flush(signalSemaphore);
    lastUploadStats_ = stats;
    return stats;
}

ComputeFrameStats Renderer::flushCompute(const rhi::Semaphore& signalSemaphore) {
    ComputeFrameStats stats = computeQueue_.flush(signalSemaphore);
    lastComputeStats_ = stats;
    return stats;
}

Renderer::GraphStats Renderer::lastGraphStats() const noexcept {
    return lastGraphStats_;
}

} // namespace nxt::renderer
