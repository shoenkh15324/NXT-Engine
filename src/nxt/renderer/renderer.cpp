#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <memory>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/renderer/passes/shadow_pass.hpp>
#include <nxt/renderer/renderer.hpp>
#include <nxt/renderer/scene/batch_list.hpp>
#include <nxt/renderer/scene/draw_list.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

/**
 * @brief 화면을 지우는 색이다.
 *
 * 배경색은 렌더러의 정책이므로 FrameContext가 아니라 여기서 정한다.
 */
constexpr rhi::ClearColor kClearColor{0.10f, 0.20f, 0.30f, 1.0f};

/// @brief offscreen RGBA→swapchain BGRA raw copy에 맞춰 clear 색의 R/B를 바꾼다.
[[nodiscard]]
constexpr rhi::ClearColor swappedClearColor(rhi::ClearColor color) noexcept {
    return {.red = color.blue, .green = color.green, .blue = color.red, .alpha = color.alpha};
}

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
    return desc.features.gpuCull && device.features().drawIndirect && device.features().drawIndirectCount &&
           !desc.shaders.indirectCullCompute.empty();
}

[[nodiscard]]
bool multiIndirectPathEnabled(const rhi::Device& device, const RendererDesc& desc, bool bindless) noexcept {
    const bool shadersPresent =
        bindless ? (!desc.shaders.sceneIndirectVertex.empty() && !desc.shaders.sceneIndirectFragment.empty())
                 : (!desc.shaders.perTextureIndirectVertex.empty() && !desc.shaders.perTextureIndirectFragment.empty());
    return desc.features.multiIndirect && device.features().drawIndirect && device.features().drawIndirectCount &&
           device.features().shaderDrawParameters && !desc.shaders.indirectCullCompute.empty() && shadersPresent;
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
      envPass_(device, makeEnvironmentPassDesc(desc, sceneColorFormat_, iblProbe_.skyCubemapLayout())),
      shadowPass_(device, makeShadowPassDesc(desc)),
      computePass_(device, desc.shaders.postProcessCompute),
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
}

void Renderer::reserveFrameResources(const RendererDesc& desc) {
    // dzn에서 렌더 루프 중 인스턴스 버퍼 할당이 장치 손실을 부르는 문제를 피한다.
    if (desc.features.instancingEnabled) {
        instanceUploader_.reserveAll(kInstanceUploadInitialCapacity);
    }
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
    // ScenePass·EnvironmentPass pipeline이 IBL set layout을 참조하므로 패스 뒤에 정리한다.
    iblProbe_.destroy();
    // ScenePass pipeline layout이 writer의 오브젝트 레코드 layout을 참조하므로
    // 파이프라인을 해제한 뒤 writer 자원을 정리한다.
    indirectGpuWriter_.destroy();
    computePass_.destroy();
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

std::uint32_t Renderer::record(rhi::CommandEncoder& encoder, const FrameContext& context, const World& world) const {
    // 오브젝트 수나 visible 수가 바뀔 때만 남긴다. 매 프레임 로그를 찍으면 측정을 방해한다.
    const std::size_t objectCount = world.objectCount();
    const std::size_t visibleCount = context.drawList.size();
    if ((objectCount != recordedObjectCount_) || (visibleCount != recordedVisibleCount_)) {
        NXT_LOG_INFO(Renderer, Passes, "record: objects={} visible={}", objectCount, visibleCount);
        recordedObjectCount_ = objectCount;
        recordedVisibleCount_ = visibleCount;
    }

    // 4-D2: 배치 목록이 있으면 이번 프레임 인스턴스를 프레임 슬롯에 복사한다.
    // 슬롯은 frameIndex로 정해지고 FrameLoop이 그 레인의 fence를 이미 기다렸으므로
    // 이전 제출을 덮어쓰지 않는다. 배치가 없으면 통계만 0으로 맞춘다.
    InstanceUploadView instanceView{};
    if (context.batchList != nullptr) {
        const std::span<const InstanceData> instances = context.batchList->instances();
        if (!instances.empty()) {
            instanceView = instanceUploader_.upload(context.frameIndex, instances);
        } else {
            instanceUploader_.clearFrame(context.frameIndex);
        }
    } else {
        instanceUploader_.clearFrame(context.frameIndex);
    }
    lastInstanceUpload_ = instanceView;

    // 5-B2/5-C4/5-C5: CPU 경로 또는 GPU 컬링·다중 간접 입력을 준비한다.
    if (!indirectGpuWriter_.gpuCull() && !indirectGpuWriter_.multiIndirect()) {
        indirectPath_.prepare(context, meshes_);
    }
    const std::uint32_t fallbackTextureIndex =
        bindless_ ? bindlessMaterialSet_->fallbackTextureIndex() : kInvalidBindlessIndex;
    indirectGpuWriter_.prepare(context, world, meshes_, textures_, bindless_, fallbackTextureIndex,
                               indirectPath_.drawBuffer(), indirectPath_.indexedDrawBuffer());
    indirectGpuWriter_.recordBarrier(encoder);

    // offscreen 경로는 카피 대상 이미지가 있을 때만 성립한다. 없으면 직접 그리는
    // 경로로 남는다 — 스위치는 만들 때 지원 여부로 이미 걸렀으므로 여기서의
    // 검사는 컨텍스트가 이미지를 싣지 않는 호출자를 위한 것이다.
    const bool useOffscreen = offscreen_ && context.colorImage.valid();

    ShadowMatrix shadowMatrix{};
    if (shadowPass_.valid()) {
        const std::optional<math::Aabb> bounds = sceneWorldBounds(world);
        if (bounds.has_value()) {
            shadowMatrix = buildDirectionalShadowMatrix(*bounds, context.lightDirectionWorld, shadowPass_.size());
        }

        // 프레임 슬롯에 광원 행렬과 sampling 파라미터를 복사한다.
        const std::size_t frameSlot = static_cast<std::size_t>(context.frameIndex) % kFrameUniformSlots;
        ShadowParams shadowParams{};
        shadowParams.lightViewProjection = shadowMatrix.viewProjection;
        shadowParams.shadowTexelSize = math::Vec4{1.0f / static_cast<float>(shadowPass_.size()),
                                                  1.0f / static_cast<float>(shadowPass_.size()), 0.0f, 0.0f};
        shadowParams.biasParams = math::Vec4{kShadowDepthBiasConstantFactor, kShadowDepthBiasSlopeFactor,
                                             kShadowDepthBiasClamp, kShadowNormalOffsetScale};
        shadowParams.pcfParams = math::Vec4{shadowPass_.pcfEnabled() ? 1.0f : 0.0f, 9.0f, 1.0f, 0.0f};
        std::memcpy(shadowParamsMapped_[frameSlot], &shadowParams, kShadowParamsSize);
    } else if (!fallbackDepthReadable_) {
        // shadow off면 scene shader가 읽을 fallback 깊이 이미지를 한 번만 전이한다.
        encoder.imageBarrier(fallbackDepthImage_.image, rhi::ImageBarrier{
                                                            .oldLayout = rhi::ImageLayout::Undefined,
                                                            .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                            .sourceStage = rhi::PipelineStage::TopOfPipe,
                                                            .sourceAccess = rhi::Access::None,
                                                            .destinationStage = rhi::PipelineStage::FragmentShader,
                                                            .destinationAccess = rhi::Access::ShaderRead,
                                                            .aspect = rhi::ImageAspect::Depth,
                                                        });
        fallbackDepthReadable_ = true;
    }

    RenderGraph graph;
    const GraphBuildResult built = buildGraph(graph, context, world, shadowMatrix, useOffscreen);
    GraphStats stats = built.stats;
    const ResourceRef swapchainColor = built.swapchainColor;
    const ResourceRef depthResource = built.depthResource;
    const ResourceRef shadowMapResource = built.shadowMapResource;

    rhi::CommandEncoder* computeEncoder = nullptr;
    if (computePass_.enabled() || indirectGpuWriter_.enabled()) {
        computeEncoder = computeQueue_.beginEncoder();
        if (computeEncoder != nullptr) {
            const std::uint32_t writerDispatches = indirectGpuWriter_.recordCompute(*computeEncoder);
            if (writerDispatches > 0u) {
                computeQueue_.noteDispatch(writerDispatches);
            }
        }
    }

    if (built.compiled.ok()) {
        if (!shadowMapResource.valid() && context.timestamps.pool.valid()) {
            // 4-C4: 그림자가 꺼진 프레임도 shadow 구간 timestamp를 채워 읽기 가능 상태로 둔다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowEnd);
        }
        if (!built.iblGenerationPending && context.timestamps.pool.valid()) {
            // 5-D5: IBL 생성은 첫 프레임에만 일어난다. 이후 프레임은 0 구간으로 남긴다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampIblBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampIblEnd);
        }
        if (!postProcessPass_.enabled() && context.timestamps.pool.valid()) {
            // 5-D5: 후처리 off 프레임도 postprocess 구간 timestamp를 0으로 채워 조회 가능하게 한다.
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessEnd);
        }

        graph.execute(encoder, computeEncoder, context, built.compiled, transientPool_,
                      [this, &context, swapchainColor, depthResource, shadowMapResource,
                       computeOutputResource = built.computeOutputResource, iblIrradiance = built.iblIrradiance,
                       iblPrefiltered = built.iblPrefiltered, iblBrdfLut = built.iblBrdfLut](ResourceRef ref) {
                          if (ref.index == swapchainColor.index) {
                              return context.colorImage;
                          }
                          if (ref.index == depthResource.index) {
                              return context.depthImage;
                          }
                          if (shadowMapResource.valid() && (ref.index == shadowMapResource.index)) {
                              return shadowPass_.image();
                          }
                          if (computeOutputResource.valid() && (ref.index == computeOutputResource.index)) {
                              return computePass_.outputImage(context.frameIndex);
                          }
                          // 5-D3: IBL 세 이미지는 IBLProbe가 소유한다. 그래프 배리어가
                          // resolveImage로 이미지를 찾는다.
                          if (iblIrradiance.valid() && (ref.index == iblIrradiance.index)) {
                              return iblProbe_.irradianceImage();
                          }
                          if (iblPrefiltered.valid() && (ref.index == iblPrefiltered.index)) {
                              return iblProbe_.prefilteredImage();
                          }
                          if (iblBrdfLut.valid() && (ref.index == iblBrdfLut.index)) {
                              return iblProbe_.brdfLutImage();
                          }
                          return rhi::Image{};
                      });
        if (built.iblGenerationPending) {
            // 5-D3: 그래프가 GPU IBL 생성 패스를 기록했다. 다음 프레임부터는
            // Sampled 상태로 가져와 생성 패스를 넣지 않는다.
            iblGenerated_ = true;
        }
    } else {
        NXT_LOG_ERROR(Renderer, Passes, "render graph compile failed: error={} detail={}",
                      static_cast<int>(built.compiled.error), built.compiled.detail);
        if (context.timestamps.pool.valid()) {
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampShadowEnd);
            if (!(iblProbe_.ready() && !iblGenerated_)) {
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblBegin);
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblEnd);
            }
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessBegin);
            encoder.writeTimestamp(context.timestamps.pool, kTimestampPostProcessEnd);
        }
        // 5-D3: 그래프를 쓰지 않는 폴백에서도 IBL을 1회 생성해야 set 5 샘플링이
        // Undefined layout에서 검증 오류를 내지 않는다. 배리어까지 포함해 직접 기록한다.
        if (iblProbe_.ready() && !iblGenerated_) {
            if (context.timestamps.pool.valid()) {
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblBegin);
            }
            iblProbe_.recordGenerationFromUndefined(encoder);
            if (context.timestamps.pool.valid()) {
                encoder.writeTimestamp(context.timestamps.pool, kTimestampIblEnd);
            }
            iblGenerated_ = true;
        }
        const std::size_t frameSlot = static_cast<std::size_t>(context.frameIndex) % kFrameUniformSlots;
        pass_->record(encoder, makeRenderPassDesc(context, kClearColor), context,
                      makeScenePassResources(frameSlot, context));
    }

    // 4-B2: 프레임 기록 중의 바인딩 수와 지금까지의 descriptor 기록 수를 합쳐 남긴다.
    const ScenePassStats passStats = pass_->lastStats();
    stats.materialBinds = passStats.materialBinds;
    stats.descriptorBinds = passStats.descriptorBinds;
    stats.draws = passStats.draws;
    stats.subDraws = passStats.subDraws;
    stats.vertices = passStats.vertices;
    stats.instances = passStats.instances;
    stats.pipelineCount = pass_->pipelineCount();
    stats.pipelineCreations = passStats.pipelineCreations;
    const std::size_t materialDescriptorUpdates = (bindless_ && bindlessMaterialSet_)
                                                      ? bindlessMaterialSet_->descriptorUpdates()
                                                      : textureUploader_->descriptorUpdates();
    stats.descriptorUpdates = pass_->descriptorUpdates() + materialDescriptorUpdates;
    const BindlessHeapStats heapStats = bindlessHeap_.stats();
    stats.bindlessAllocations = heapStats.allocationCount;
    stats.bindlessReallocations = heapStats.reallocationCount;
    stats.bindlessMemoryBytes =
        heapStats.memoryBytes + (bindlessMaterialSet_ ? BindlessMaterialSet::memoryBytes() : 0u);
    stats.transientBytes = transientPool_.cachedBytes();
    stats.shadowResolution = shadowPass_.valid() ? shadowPass_.size() : 0u;
    stats.shadowMemoryBytes = shadowPass_.valid() ? shadowPass_.memoryBytes() : 0u;
    stats.iblMemoryBytes = iblProbe_.gpuBytes();
    stats.postprocessMemoryBytes =
        postProcessPass_.enabled() ? PostProcessPass::transientMemoryBytes(context.extent) : 0u;
    const bool multiIndirectActive = indirectGpuWriter_.multiIndirect() && indirectGpuWriter_.ready();
    if (multiIndirectActive) {
        const std::size_t segmentCount = indirectGpuWriter_.multiSegments().size();
        stats.batches = segmentCount;
        stats.instancesPerDraw =
            (segmentCount > 0) ? static_cast<double>(passStats.subDraws) / static_cast<double>(segmentCount) : 0.0;
    } else if (context.batchList != nullptr) {
        stats.batches = context.batchList->batchCount();
        stats.instancesPerDraw = context.batchList->medianInstancesPerDraw();
    }

    const InstanceUploadStats uploadStats = instanceUploader_.stats();
    stats.instanceUploadBytes = uploadStats.uploadedBytes;
    stats.instanceBufferCount = uploadStats.bufferCount;
    stats.instanceBufferBytes = uploadStats.allocatedBytes;
    stats.instanceAllocationCount = uploadStats.allocationCount;

    stats.indirectDraws = passStats.indirectDraws;
    const IndirectPathStats indirectStats = indirectPath_.stats();
    stats.indirectUploadBytes = indirectStats.drawUpload.uploadedBytes + indirectStats.indexedUpload.uploadedBytes;
    stats.indirectBufferCount = indirectStats.drawUpload.bufferCount + indirectStats.indexedUpload.bufferCount +
                                indirectGpuWriter_.bufferCount();
    stats.indirectBufferBytes = indirectStats.drawUpload.allocatedBytes + indirectStats.indexedUpload.allocatedBytes +
                                indirectGpuWriter_.bufferBytes();
    stats.indirectAllocationCount = indirectStats.drawUpload.allocationCount +
                                    indirectStats.indexedUpload.allocationCount +
                                    indirectGpuWriter_.bufferAllocationCount();

    stats.uploadQueueActive = uploadQueue_.active();
    stats.uploadBytes = lastUploadStats_.bytes;
    stats.uploadCount = lastUploadStats_.uploads;
    stats.computeQueueActive = computeQueue_.active();
    stats.computeDispatches = lastComputeStats_.dispatches;

    lastGraphStats_ = stats;

    return static_cast<std::uint32_t>(passStats.draws);
}

Renderer::GraphBuildResult Renderer::buildGraph(RenderGraph& graph, const FrameContext& context, const World& world,
                                                const ShadowMatrix& shadowMatrix, bool useOffscreen) const {
    GraphBuildResult result{};
    result.compiled.error = GraphError::UnknownResource;
    result.compiled.detail = "graph resources were not imported";

    const bool skyOn = context.environment.skybox != SkyboxMode::Off;
    const bool gridOn = context.environment.grid;

    {
        NXT_PROFILE_SCOPE("graph");

        // 4-C3 패스 순서: shadow → sky → scene → grid → copy. 그림자 패스는 그림자
        // 맵을 깊이로 쓰고, 씬 패스는 그 맵을 sampled로 읽어 배리어를 받는다.
        // 4-A5: 스카이는 비우고, 씬은 스카이 결과를 이어받아(Load) 그리고,
        // 그리드는 씬 깊이를 검사해 덮는다.
        std::optional<ResourceRef> computeOutput;
        if (computePass_.enabled()) {
            computeOutput =
                graph.importResource("computeOutput", computePass_.outputView(context.frameIndex),
                                     computePass_.outputFormat(), ResourceUsage::Sampled, ResourceUsage::Sampled);
            if (computeOutput.has_value()) {
                result.computeOutputResource = *computeOutput;
                (void)computePass_.declare(
                    graph, *computeOutput,
                    [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext, const PassResources&) {
                        computePass_.record(encoder, frameContext.frameIndex);
                        computeQueue_.noteDispatch();
                    });
            }
        }

        // 5-D3: IBL 세 자원은 IBLProbe가 소유하는 persistent 이미지다. 첫 프레임은
        // Undefined로 가져와 GPU IBL 패스(iblIrradiance·iblPrefilter·iblBrdf)가
        // StorageWrite로 1회 기록하고, 이후 프레임은 Sampled로 가져와 생성 패스 없이
        // 읽는다. main·sky 패스가 sampled 읽기를 선언하므로 그래프가 순서·배리어를 보장한다.
        std::optional<SceneIblReads> iblReads;
        if (iblProbe_.ready()) {
            const bool generateIbl = !iblGenerated_;
            const ResourceUsage iblInitialUsage = generateIbl ? ResourceUsage::Undefined : ResourceUsage::Sampled;
            const std::optional<ResourceUsage> iblFinalUsage =
                generateIbl ? std::optional<ResourceUsage>{ResourceUsage::Sampled} : std::nullopt;
            const auto iblIrradiance = graph.importResource("iblIrradiance", iblProbe_.irradianceView(), kIblFormat,
                                                            iblInitialUsage, iblFinalUsage, 1, kIblCubemapFaceCount);
            const auto iblPrefiltered =
                graph.importResource("iblPrefiltered", iblProbe_.prefilteredView(), kIblFormat, iblInitialUsage,
                                     iblFinalUsage, iblProbe_.prefilterMipLevels(), kIblCubemapFaceCount);
            const auto iblBrdfLut =
                graph.importResource("iblBrdfLut", iblProbe_.brdfLutView(), kIblFormat, iblInitialUsage, iblFinalUsage);
            if (iblIrradiance.has_value() && iblPrefiltered.has_value() && iblBrdfLut.has_value()) {
                SceneIblReads reads{};
                reads.irradiance = *iblIrradiance;
                reads.prefiltered = *iblPrefiltered;
                reads.brdfLut = *iblBrdfLut;
                iblReads = reads;
                result.iblIrradiance = *iblIrradiance;
                result.iblPrefiltered = *iblPrefiltered;
                result.iblBrdfLut = *iblBrdfLut;
                if (generateIbl) {
                    result.iblGenerationPending = true;
                    // 그래픽스 encoder에 render pass 밖 dispatch로 기록한다. compute 큐
                    // 이중 제출 동기화가 필요 없고 배리어도 한 encoder에서 끝난다.
                    (void)graph.addPass(PassDesc{
                        .name = "iblIrradiance",
                        .reads = {},
                        .writes =
                            {
                                ResourceAccess{
                                    .resource = *iblIrradiance,
                                    .usage = ResourceUsage::StorageWrite,
                                },
                            },
                        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                           const PassResources&) {
                            if (frameContext.timestamps.pool.valid()) {
                                encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampIblBegin);
                            }
                            iblProbe_.recordIrradiancePass(encoder);
                        },
                    });
                    (void)graph.addPass(PassDesc{
                        .name = "iblPrefilter",
                        .reads = {},
                        .writes =
                            {
                                ResourceAccess{
                                    .resource = *iblPrefiltered,
                                    .usage = ResourceUsage::StorageWrite,
                                },
                            },
                        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext&,
                                           const PassResources&) { iblProbe_.recordPrefilterPass(encoder); },
                    });
                    (void)graph.addPass(PassDesc{
                        .name = "iblBrdf",
                        .reads = {},
                        .writes =
                            {
                                ResourceAccess{
                                    .resource = *iblBrdfLut,
                                    .usage = ResourceUsage::StorageWrite,
                                },
                            },
                        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                           const PassResources&) {
                            iblProbe_.recordBrdfPass(encoder);
                            if (frameContext.timestamps.pool.valid()) {
                                encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampIblEnd);
                            }
                        },
                    });
                }
            }
        }

        std::optional<ResourceRef> shadowMap;
        if (shadowPass_.valid()) {
            // 그림자 맵은 ShadowPass가 소유하는 persistent 자원이다. 프레임 시작과
            // 끝 모두 sampled 상태로 두고, 렌더 패스 시작이 DepthWrite 전이를 맡는다.
            shadowMap = graph.importResource("shadowMap", shadowPass_.samplerView(), kShadowMapFormat,
                                             ResourceUsage::Sampled, ResourceUsage::Sampled);
        }

        const bool postProcessOn = postProcessPass_.enabled();
        const bool useOffscreenTarget = useOffscreen && !postProcessOn;

        std::optional<ResourceRef> color;
        std::optional<ResourceRef> sceneColor;
        std::optional<ResourceRef> bloomExtract;
        std::optional<ResourceRef> bloomBlurTemp;
        std::optional<ResourceRef> bloomBlur;
        const rhi::Extent2D bloomExtent{std::max(1u, context.extent.width / 2u),
                                        std::max(1u, context.extent.height / 2u)};
        if (useOffscreenTarget) {
            color = graph.importResource("color", context.color, context.colorFormat, ResourceUsage::Present,
                                         ResourceUsage::Present);
            sceneColor = graph.createResource(ResourceDesc{
                .name = "sceneColor",
                .format = sceneColorFormat_,
                .extent = context.extent,
                .mipLevels = 1,
            });
        } else {
            color = graph.importResource("color", context.color, context.colorFormat);
            if (postProcessOn) {
                sceneColor = graph.createResource(ResourceDesc{
                    .name = "hdrScene", .format = kHdrColorFormat, .extent = context.extent, .mipLevels = 1});
                bloomExtract = graph.createResource(ResourceDesc{
                    .name = "bloomExtract", .format = kHdrColorFormat, .extent = bloomExtent, .mipLevels = 1});
                bloomBlurTemp = graph.createResource(ResourceDesc{
                    .name = "bloomBlurTemp", .format = kHdrColorFormat, .extent = bloomExtent, .mipLevels = 1});
                bloomBlur = graph.createResource(ResourceDesc{
                    .name = "bloomBlur", .format = kHdrColorFormat, .extent = bloomExtent, .mipLevels = 1});
            }
        }
        const auto depth = graph.importResource("depth", context.depth, context.depthFormat, ResourceUsage::DepthWrite);

        const bool shadowReady = !shadowPass_.valid() || shadowMap.has_value();
        const bool intermediatesReady = (!useOffscreenTarget || sceneColor.has_value()) &&
                                        (!postProcessOn || (sceneColor.has_value() && bloomExtract.has_value() &&
                                                            bloomBlurTemp.has_value() && bloomBlur.has_value()));
        if (color.has_value() && depth.has_value() && shadowReady && intermediatesReady) {
            result.swapchainColor = *color;
            result.depthResource = *depth;
            if (shadowMap.has_value()) {
                result.shadowMapResource = *shadowMap;
            }
            const ResourceRef sceneTarget = sceneColor.has_value() ? *sceneColor : *color;
            const rhi::Format sceneTargetFormat = sceneColor.has_value() ? sceneColorFormat_ : context.colorFormat;
            const bool swapColorChannels = needsChannelSwap(sceneTargetFormat, context.colorFormat);
            const rhi::ClearColor clearColor = swapColorChannels ? swappedClearColor(kClearColor) : kClearColor;

            if (shadowMap.has_value()) {
                (void)shadowPass_.declare(
                    graph, *shadowMap,
                    [this, &world, shadowMatrix](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                                 const PassResources&) {
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampShadowBegin);
                        }
                        shadowPass_.record(encoder, world, meshes_, shadowMatrix);
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampShadowEnd);
                        }
                    });
            }

            if (skyOn) {
                std::optional<ResourceRef> skyEnvironment;
                if (iblReads.has_value() && (context.environment.skybox == SkyboxMode::Cubemap)) {
                    skyEnvironment = iblReads->prefiltered;
                }
                (void)envPass_.declareSky(graph, sceneTarget, skyEnvironment,
                                          [this, sceneTarget, sceneTargetFormat,
                                           clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                                       const PassResources& resources) {
                                              rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                                              target.color = resources.view(sceneTarget);
                                              target.colorFormat = sceneTargetFormat;
                                              target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                                              target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                                              target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                                              envPass_.recordSky(encoder, target, frameContext,
                                                                 (iblProbe_.ready() && iblProbe_.enabled())
                                                                     ? iblProbe_.skyCubemapSet()
                                                                     : rhi::DescriptorSet{});
                                          });
            }

            const rhi::ImageLayout sceneFinalLayout = (gridOn || useOffscreenTarget || postProcessOn)
                                                          ? rhi::ImageLayout::ColorAttachmentOptimal
                                                          : rhi::ImageLayout::PresentSrc;
            (void)pass_->declare(
                graph, sceneTarget, *depth, shadowMap, computeOutput, iblReads,
                [this, sceneTarget, sceneTargetFormat, skyOn, gridOn, sceneFinalLayout, clearColor](
                    rhi::CommandEncoder& encoder, const FrameContext& frameContext, const PassResources& resources) {
                    rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                    target.color = resources.view(sceneTarget);
                    target.colorFormat = sceneTargetFormat;
                    if (skyOn) {
                        target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                    }
                    target.colorFinalLayout = sceneFinalLayout;
                    target.storeDepth = gridOn;
                    const std::size_t frameSlot =
                        static_cast<std::size_t>(frameContext.frameIndex) % kFrameUniformSlots;
                    pass_->record(encoder, target, frameContext, makeScenePassResources(frameSlot, frameContext));
                });

            if (gridOn) {
                const bool gridTargetConsumedLater = useOffscreenTarget || postProcessOn;
                (void)envPass_.declareGrid(graph, sceneTarget, *depth,
                                           [this, sceneTarget, sceneTargetFormat, gridTargetConsumedLater,
                                            clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                                        const PassResources& resources) {
                                               rhi::RenderPassDesc target =
                                                   makeRenderPassDesc(frameContext, clearColor);
                                               target.color = resources.view(sceneTarget);
                                               target.colorFormat = sceneTargetFormat;
                                               target.colorLoadOp = rhi::AttachmentLoadOp::Load;
                                               target.depthLoadOp = rhi::AttachmentLoadOp::Load;
                                               target.colorFinalLayout = gridTargetConsumedLater
                                                                             ? rhi::ImageLayout::ColorAttachmentOptimal
                                                                             : rhi::ImageLayout::PresentSrc;
                                               envPass_.recordGrid(encoder, target, frameContext);
                                           });
            }

            if (postProcessOn) {
                const ResourceRef hdrScene = *sceneColor;
                const ResourceRef bloomExtractTarget = *bloomExtract;
                const ResourceRef bloomTempTarget = *bloomBlurTemp;
                const ResourceRef bloomBlurTarget = *bloomBlur;
                const ResourceRef finalColor = *color;

                (void)postProcessPass_.declareBloomExtract(
                    graph, hdrScene, bloomExtractTarget,
                    [this, hdrScene, bloomExtractTarget, bloomExtent, clearColor](rhi::CommandEncoder& encoder,
                                                                                  const FrameContext& frameContext,
                                                                                  const PassResources& resources) {
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampPostProcessBegin);
                        }
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(bloomExtractTarget);
                        target.colorFormat = kHdrColorFormat;
                        target.extent = bloomExtent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                        target.storeDepth = false;
                        postProcessPass_.recordBloomExtract(encoder, target, frameContext.frameIndex,
                                                            resources.view(hdrScene));
                    });

                (void)postProcessPass_.declareBloomBlur(
                    graph, bloomExtractTarget, bloomTempTarget, true,
                    [this, bloomExtractTarget, bloomTempTarget, bloomExtent,
                     clearColor](rhi::CommandEncoder& encoder, const FrameContext& frameContext,
                                 const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(bloomTempTarget);
                        target.colorFormat = kHdrColorFormat;
                        target.extent = bloomExtent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                        target.storeDepth = false;
                        postProcessPass_.recordBloomBlur(encoder, target, frameContext.frameIndex,
                                                         resources.view(bloomExtractTarget), true);
                    });

                (void)postProcessPass_.declareBloomBlur(
                    graph, bloomTempTarget, bloomBlurTarget, false,
                    [this, bloomTempTarget, bloomBlurTarget, bloomExtent, clearColor](rhi::CommandEncoder& encoder,
                                                                                      const FrameContext& frameContext,
                                                                                      const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(bloomBlurTarget);
                        target.colorFormat = kHdrColorFormat;
                        target.extent = bloomExtent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::ColorAttachmentOptimal;
                        target.storeDepth = false;
                        postProcessPass_.recordBloomBlur(encoder, target, frameContext.frameIndex,
                                                         resources.view(bloomTempTarget), false);
                    });

                (void)postProcessPass_.declareTonemap(
                    graph, hdrScene, bloomBlurTarget, finalColor,
                    [this, hdrScene, bloomBlurTarget, finalColor, clearColor](rhi::CommandEncoder& encoder,
                                                                              const FrameContext& frameContext,
                                                                              const PassResources& resources) {
                        rhi::RenderPassDesc target = makeRenderPassDesc(frameContext, clearColor);
                        target.color = resources.view(finalColor);
                        target.colorFormat = frameContext.colorFormat;
                        target.extent = frameContext.extent;
                        target.colorLoadOp = rhi::AttachmentLoadOp::Clear;
                        target.depthLoadOp = rhi::AttachmentLoadOp::DontCare;
                        target.colorFinalLayout = rhi::ImageLayout::PresentSrc;
                        target.storeDepth = false;
                        postProcessPass_.recordTonemap(encoder, target, frameContext.frameIndex,
                                                       resources.view(hdrScene), resources.view(bloomBlurTarget));
                        if (frameContext.timestamps.pool.valid()) {
                            encoder.writeTimestamp(frameContext.timestamps.pool, kTimestampPostProcessEnd);
                        }
                    });
            } else if (useOffscreenTarget) {
                (void)copyPass_.declare(graph, sceneTarget, *color,
                                        [this, sceneTarget](rhi::CommandEncoder& encoder,
                                                            const FrameContext& frameContext,
                                                            const PassResources& resources) {
                                            copyPass_.record(encoder, resources.image(sceneTarget),
                                                             frameContext.colorImage, frameContext.extent);
                                        });
            }
            result.compiled = graph.compile();
        }
    }

    logGraphStats(graph, result.compiled, result.stats);
    return result;
}

void Renderer::logGraphStats(const RenderGraph& graph, const CompileResult& compiled, GraphStats& stats) const {
    stats.passCount = graph.passCount();
    if (!compiled.ok()) {
        return;
    }
    for (const PassBarrierPlan& plan : compiled.passPlans) {
        stats.barrierCount += plan.barriers.size();
    }
    stats.barrierCount += compiled.finalBarriers.size();

    // 패스 순서가 바뀔 때만 로그로 남긴다. 실행 순서가 선언과 어긋나지
    // 않았는지 캡처·벤치마크 로그에서 그대로 읽을 수 있도록 한다.
    std::string order;
    for (const std::size_t passIndex : compiled.passOrder) {
        if (!order.empty()) {
            order += ",";
        }
        order += graph.passName(passIndex);
    }
    if (order != lastGraphOrder_) {
        NXT_LOG_INFO(Renderer, Passes, "graph order: {}", order);
        lastGraphOrder_ = order;
    }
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
