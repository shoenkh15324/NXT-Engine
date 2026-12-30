#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/ibl/ibl_probe.hpp>
#include <span>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

/// @brief pre-filtered 밉 수를 밉 0 해상도가 지원하는 범위로 클램프한다.
[[nodiscard]]
std::uint32_t clampPrefilterMipLevels(std::uint32_t size, std::uint32_t requested) noexcept {
    std::uint32_t maxLevels = 1;
    std::uint32_t extent = (size == 0u) ? 1u : size;
    while (extent > 1u) {
        extent >>= 1u;
        ++maxLevels;
    }
    return std::max(1u, std::min(requested, maxLevels));
}

/// @brief 큐브맵 한 면의 지정 밉 해상도이다.
[[nodiscard]]
std::uint32_t cubeMipExtent(std::uint32_t size, std::uint32_t mip) noexcept {
    return (size == 0u) ? 0u : std::max(1u, size >> std::min(mip, 31u));
}

/// @brief 큐브맵 전체 밉 체인 바이트 수이다. RGBA32F(16바이트/텍셀)로 계산한다 (5-D3).
[[nodiscard]]
std::uint64_t cubeBytes(std::uint32_t size, std::uint32_t mipLevels) noexcept {
    std::uint64_t texels = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = cubeMipExtent(size, mip);
        texels += static_cast<std::uint64_t>(extent) * extent;
    }
    return texels * kIblCubemapFaceCount * 16u;
}

/// @brief pre-filtered 면별 뷰·set 색인이다. 밉마다 여섯 면이 이어진다.
[[nodiscard]]
constexpr std::size_t prefilterFaceIndex(std::uint32_t mip, std::uint32_t face) noexcept {
    return (static_cast<std::size_t>(mip) * kIblCubemapFaceCount) + face;
}

/// @brief irradiance 패스 push constant이다. GLSL Params 블록과 같은 배치다.
struct alignas(16) IrradiancePush {
    std::uint32_t sampleCount = 1;
    std::uint32_t extent = 1;
    std::uint32_t face = 0;
    std::uint32_t enabled = 0;
};

/// @brief pre-filtered 패스 push constant이다. GLSL Params 블록과 같은 배치다.
struct alignas(16) PrefilterPush {
    std::uint32_t sampleCount = 1;
    std::uint32_t extent = 1;
    std::uint32_t face = 0;
    std::uint32_t enabled = 0;
    float roughness = 0.0f;
};

/// @brief BRDF 패스 push constant이다. GLSL Params 블록과 같은 배치다.
struct alignas(16) BrdfPush {
    std::uint32_t sampleCount = 1;
    std::uint32_t size = 1;
    std::uint32_t enabled = 0;
};

/// @brief localSize 텍셀 묶음 단위로 필요한 workgroup 수를 만든다.
[[nodiscard]]
std::uint32_t workgroupsFor(std::uint32_t extent, std::uint32_t localSize) noexcept {
    const std::uint32_t safeExtent = std::max(1u, extent);
    return ((safeExtent + localSize) - 1u) / localSize;
}

} // namespace

IBLProbe::IBLProbe(const rhi::Device& device, const IBLProbeDesc& desc) : device_{device}, enabled_{desc.enabled} {
    // 5-D3: 생성 시에는 자원·descriptor·파이프라인만 만든다. 픽셀 데이터의 CPU 적분과
    // submit + waitFence 동기 업로드는 하지 않는다 — 첫 프레임 그래프의 GPU IBL 패스가
    // persistent 이미지에 1회 기록한다. 그래서 생성자가 GPU를 기다리지 않는다.
    const bool shadersPresent =
        !desc.irradianceShader.empty() && !desc.prefilterShader.empty() && !desc.brdfLutShader.empty();
    if (!shadersPresent) {
        if (enabled_) {
            NXT_ASSERT_MSG(false, "IBL이 켜졌으면 세 GPU IBL compute 셰이더가 필요하다.");
            NXT_LOG_ERROR(Renderer, Passes, "ibl probe: compute shaders missing; ibl resources not created");
        }
        // 자원을 만들지 않은 채로 둔다. Renderer는 ready()가 false일 때 set 5 바인딩,
        // cubemap 스카이, GPU IBL 패스 선언을 모두 건너뛴다.
        return;
    }

    if (enabled_) {
        irradianceSize_ = std::max(1u, desc.irradianceSize);
        prefilterSize_ = std::max(1u, desc.prefilterSize);
        prefilterMipLevels_ = clampPrefilterMipLevels(prefilterSize_, desc.prefilterMipLevels);
        brdfLutSize_ = std::max(1u, desc.brdfLutSize);
        irradianceSamples_ = std::max(1u, desc.irradianceSamples);
        prefilterSamples_ = std::max(1u, desc.prefilterSamples);
        brdfSamples_ = std::max(1u, desc.brdfSamples);
    } else {
        // 꺼진 IBL은 1x1 zero 자원만 만든다. GPU 패스가 enabled=0 push constant로
        // 0을 한 번 기록해 셰이더의 IBL 기여를 0으로 만든다.
        irradianceSize_ = 1;
        prefilterSize_ = 1;
        prefilterMipLevels_ = 1;
        brdfLutSize_ = 1;
        irradianceSamples_ = 1;
        prefilterSamples_ = 1;
        brdfSamples_ = 1;
    }
    maxPrefilterLod_ = iblMaxPrefilterLod(prefilterMipLevels_);
    gpuBytes_ = cubeBytes(irradianceSize_, 1u) + cubeBytes(prefilterSize_, prefilterMipLevels_) +
                (static_cast<std::uint64_t>(brdfLutSize_) * brdfLutSize_ * 16u);

    iblSampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                                  .magFilter = rhi::Filter::Linear,
                                                  .minFilter = rhi::Filter::Linear,
                                                  .mipmapMode = rhi::MipmapMode::Linear,
                                                  .addressU = rhi::AddressMode::ClampToEdge,
                                                  .addressV = rhi::AddressMode::ClampToEdge,
                                              });
    lutSampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                                  .magFilter = rhi::Filter::Linear,
                                                  .minFilter = rhi::Filter::Linear,
                                                  .mipmapMode = rhi::MipmapMode::Nearest,
                                                  .addressU = rhi::AddressMode::ClampToEdge,
                                                  .addressV = rhi::AddressMode::ClampToEdge,
                                              });

    const std::array<rhi::DescriptorBinding, 3> sceneBindings{{
        {.binding = 0, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
        {.binding = 1, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
        {.binding = 2, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
    }};
    sceneLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = sceneBindings});

    const std::array<rhi::DescriptorBinding, 1> skyBindings{{
        {.binding = 0, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
    }};
    skyLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = skyBindings});

    const std::array<rhi::DescriptorBinding, 1> storageBindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageImage, .stage = rhi::ShaderStage::Compute, .count = 1},
    }};
    storageLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = storageBindings});

    // --- persistent 이미지. Storage(생성 패스) | Sampled(씬·스카이) 한 세트로 만든다 ---
    irradianceImage_ = rhi::createImage(
        device_, rhi::ImageDesc{
                     .extent = {irradianceSize_, irradianceSize_},
                     .format = kIblFormat,
                     .usage = rhi::ImageUsage::Storage | rhi::ImageUsage::Sampled,
                     .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                     .mipLevels = 1,
                     .arrayLayers = kIblCubemapFaceCount,
                     .cubemap = true,
                 });
    irradianceView_ = rhi::createImageView(
        device_, rhi::ImageViewDesc{
                     .image = irradianceImage_.image,
                     .format = kIblFormat,
                     .baseMipLevel = 0,
                     .mipLevelCount = 1,
                     .aspect = rhi::ImageAspect::Color,
                     .baseArrayLayer = 0,
                     .arrayLayerCount = kIblCubemapFaceCount,
                     .cubemap = true,
                 });
    for (std::uint32_t face = 0; face < kIblCubemapFaceCount; ++face) {
        irradianceFaceViews_[face] = rhi::createImageView(
            device_, rhi::ImageViewDesc{
                         .image = irradianceImage_.image,
                         .format = kIblFormat,
                         .baseMipLevel = 0,
                         .mipLevelCount = 1,
                         .aspect = rhi::ImageAspect::Color,
                         .baseArrayLayer = face,
                         .arrayLayerCount = 1,
                         .cubemap = false,
                     });
    }

    prefilteredImage_ = rhi::createImage(
        device_, rhi::ImageDesc{
                     .extent = {prefilterSize_, prefilterSize_},
                     .format = kIblFormat,
                     .usage = rhi::ImageUsage::Storage | rhi::ImageUsage::Sampled,
                     .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                     .mipLevels = prefilterMipLevels_,
                     .arrayLayers = kIblCubemapFaceCount,
                     .cubemap = true,
                 });
    prefilteredView_ = rhi::createImageView(
        device_, rhi::ImageViewDesc{
                     .image = prefilteredImage_.image,
                     .format = kIblFormat,
                     .baseMipLevel = 0,
                     .mipLevelCount = prefilterMipLevels_,
                     .aspect = rhi::ImageAspect::Color,
                     .baseArrayLayer = 0,
                     .arrayLayerCount = kIblCubemapFaceCount,
                     .cubemap = true,
                 });
    prefilterFaceViews_.resize(static_cast<std::size_t>(prefilterMipLevels_) * kIblCubemapFaceCount);
    for (std::uint32_t mip = 0; mip < prefilterMipLevels_; ++mip) {
        for (std::uint32_t face = 0; face < kIblCubemapFaceCount; ++face) {
            prefilterFaceViews_[prefilterFaceIndex(mip, face)] = rhi::createImageView(
                device_, rhi::ImageViewDesc{
                             .image = prefilteredImage_.image,
                             .format = kIblFormat,
                             .baseMipLevel = mip,
                             .mipLevelCount = 1,
                             .aspect = rhi::ImageAspect::Color,
                             .baseArrayLayer = face,
                             .arrayLayerCount = 1,
                             .cubemap = false,
                         });
        }
    }

    brdfLutImage_ = rhi::createImage(
        device_, rhi::ImageDesc{
                     .extent = {brdfLutSize_, brdfLutSize_},
                     .format = kIblFormat,
                     .usage = rhi::ImageUsage::Storage | rhi::ImageUsage::Sampled,
                     .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                     .mipLevels = 1,
                 });
    brdfLutView_ = rhi::createImageView(
        device_, rhi::ImageViewDesc{
                     .image = brdfLutImage_.image,
                     .format = kIblFormat,
                     .baseMipLevel = 0,
                     .mipLevelCount = 1,
                     .aspect = rhi::ImageAspect::Color,
                     .baseArrayLayer = 0,
                     .arrayLayerCount = 1,
                     .cubemap = false,
                 });

    // --- descriptor pool: 씬 1 + 스카이 1 + 면별 storage 셋 (5-D3) ---
    const std::uint32_t prefilterSetCount = prefilterMipLevels_ * kIblCubemapFaceCount;
    // set 수: 씬 1 + 스카이 1 + irradiance 면 6 + prefiltered 밉·면 + BRDF 1.
    pool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{
                     .maxSets = 3u + kIblCubemapFaceCount + prefilterSetCount,
                     .combinedImageSamplers = 4,
                     .storageImages = 1u + kIblCubemapFaceCount + prefilterSetCount,
                 });
    sceneSet_ = rhi::allocateDescriptorSet(device_, pool_, sceneLayout_);
    skySet_ = rhi::allocateDescriptorSet(device_, pool_, skyLayout_);
    for (std::uint32_t face = 0; face < kIblCubemapFaceCount; ++face) {
        irradianceFaceSets_[face] = rhi::allocateDescriptorSet(device_, pool_, storageLayout_);
    }
    prefilterFaceSets_.resize(static_cast<std::size_t>(prefilterSetCount));
    for (std::uint32_t index = 0; index < prefilterSetCount; ++index) {
        prefilterFaceSets_[index] = rhi::allocateDescriptorSet(device_, pool_, storageLayout_);
    }
    brdfSet_ = rhi::allocateDescriptorSet(device_, pool_, storageLayout_);

    rhi::updateCombinedImageSampler(device_, sceneSet_, 0, irradianceView_, iblSampler_);
    rhi::updateCombinedImageSampler(device_, sceneSet_, 1, prefilteredView_, iblSampler_);
    rhi::updateCombinedImageSampler(device_, sceneSet_, 2, brdfLutView_, lutSampler_);
    rhi::updateCombinedImageSampler(device_, skySet_, 0, prefilteredView_, iblSampler_);
    for (std::uint32_t face = 0; face < kIblCubemapFaceCount; ++face) {
        rhi::updateStorageImage(device_, irradianceFaceSets_[face], 0, irradianceFaceViews_[face]);
    }
    for (std::uint32_t index = 0; index < prefilterSetCount; ++index) {
        rhi::updateStorageImage(device_, prefilterFaceSets_[index], 0, prefilterFaceViews_[index]);
    }
    rhi::updateStorageImage(device_, brdfSet_, 0, brdfLutView_);

    // --- GPU IBL 생성 파이프라인 3종 ---
    irradianceShader_ = rhi::createShader(device_, desc.irradianceShader);
    prefilterShader_ = rhi::createShader(device_, desc.prefilterShader);
    brdfLutShader_ = rhi::createShader(device_, desc.brdfLutShader);

    const std::array<rhi::DescriptorSetLayout, 1> storageSetLayouts{{storageLayout_}};
    const std::array<rhi::PushConstantRange, 1> irradianceRanges{{
        rhi::PushConstantRange{.stage = rhi::ShaderStage::Compute, .offset = 0, .size = sizeof(IrradiancePush)},
    }};
    const std::array<rhi::PushConstantRange, 1> prefilterRanges{{
        rhi::PushConstantRange{.stage = rhi::ShaderStage::Compute, .offset = 0, .size = sizeof(PrefilterPush)},
    }};
    const std::array<rhi::PushConstantRange, 1> brdfRanges{{
        rhi::PushConstantRange{.stage = rhi::ShaderStage::Compute, .offset = 0, .size = sizeof(BrdfPush)},
    }};
    irradiancePipeline_ = rhi::createComputePipeline(
        device_, rhi::ComputePipelineDesc{
                     .computeShader = irradianceShader_,
                     .pushConstants = irradianceRanges,
                     .descriptorSetLayouts = storageSetLayouts,
                 });
    prefilterPipeline_ = rhi::createComputePipeline(
        device_, rhi::ComputePipelineDesc{
                     .computeShader = prefilterShader_,
                     .pushConstants = prefilterRanges,
                     .descriptorSetLayouts = storageSetLayouts,
                 });
    brdfLutPipeline_ = rhi::createComputePipeline(
        device_, rhi::ComputePipelineDesc{
                     .computeShader = brdfLutShader_,
                     .pushConstants = brdfRanges,
                     .descriptorSetLayouts = storageSetLayouts,
                 });

    ready_ = true;
    NXT_LOG_INFO(Renderer, Passes,
                 "ibl probe created: irradiance={}x{} prefilter={}x{}x{}mips brdf={}x{} gpuBytes={} maxLod={:.1f} "
                 "generation=gpu-first-frame",
                 irradianceSize_, irradianceSize_, prefilterSize_, prefilterSize_, prefilterMipLevels_, brdfLutSize_,
                 brdfLutSize_, gpuBytes_, maxPrefilterLod_);
}

IBLProbe::~IBLProbe() {
    destroy();
}

void IBLProbe::recordIrradiancePass(rhi::CommandEncoder& encoder) const {
    if (!ready_) {
        return;
    }
    encoder.setComputePipeline(irradiancePipeline_);
    // 면마다 그 면의 2D storage 뷰를 bind하고 dispatch한다. local 4x4로 한 면을 채운다.
    for (std::uint32_t face = 0; face < kIblCubemapFaceCount; ++face) {
        encoder.bindDescriptorSet(irradianceFaceSets_[face], 0);
        const IrradiancePush push{
            .sampleCount = irradianceSamples_,
            .extent = irradianceSize_,
            .face = face,
            .enabled = enabled_ ? 1u : 0u,
        };
        encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&push, 1}));
        encoder.dispatch(workgroupsFor(irradianceSize_, 4u), workgroupsFor(irradianceSize_, 4u), 1);
    }
}

void IBLProbe::recordPrefilterPass(rhi::CommandEncoder& encoder) const {
    if (!ready_) {
        return;
    }
    encoder.setComputePipeline(prefilterPipeline_);
    // 밉마다 roughness가 달라진다. 한 그래프 패스 안에서 밉·면별로 bind·dispatch한다.
    for (std::uint32_t mip = 0; mip < prefilterMipLevels_; ++mip) {
        const std::uint32_t extent = cubeMipExtent(prefilterSize_, mip);
        const float roughness = (prefilterMipLevels_ > 1u)
                                    ? static_cast<float>(mip) / static_cast<float>(prefilterMipLevels_ - 1u)
                                    : 0.0f;
        for (std::uint32_t face = 0; face < kIblCubemapFaceCount; ++face) {
            encoder.bindDescriptorSet(prefilterFaceSets_[prefilterFaceIndex(mip, face)], 0);
            const PrefilterPush push{
                .sampleCount = prefilterSamples_,
                .extent = extent,
                .face = face,
                .enabled = enabled_ ? 1u : 0u,
                .roughness = roughness,
            };
            encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&push, 1}));
            encoder.dispatch(workgroupsFor(extent, 4u), workgroupsFor(extent, 4u), 1);
        }
    }
}

void IBLProbe::recordBrdfPass(rhi::CommandEncoder& encoder) const {
    if (!ready_) {
        return;
    }
    encoder.setComputePipeline(brdfLutPipeline_);
    encoder.bindDescriptorSet(brdfSet_, 0);
    const BrdfPush push{
        .sampleCount = brdfSamples_,
        .size = brdfLutSize_,
        .enabled = enabled_ ? 1u : 0u,
    };
    encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&push, 1}));
    // local 8x8로 LUT 전체를 채운다.
    encoder.dispatch(workgroupsFor(brdfLutSize_, 8u), workgroupsFor(brdfLutSize_, 8u), 1);
}

void IBLProbe::recordGenerationFromUndefined(rhi::CommandEncoder& encoder) const {
    if (!ready_) {
        return;
    }
    // 그래프를 쓰지 않는 폴백 경로다. 세 이미지를 Undefined→General로 옮겨 쓰고
    // 다시 ShaderReadOnlyOptimal로 돌려 씬·스카이 샘플링 계약을 맞춘다 (5-D3).
    const auto beginPass = [&encoder](const rhi::ImageAllocation& image, std::uint32_t mipLevels,
                                      std::uint32_t layers) {
        encoder.imageBarrier(image.image, rhi::ImageBarrier{
                                              .oldLayout = rhi::ImageLayout::Undefined,
                                              .newLayout = rhi::ImageLayout::General,
                                              .sourceStage = rhi::PipelineStage::TopOfPipe,
                                              .sourceAccess = rhi::Access::None,
                                              .destinationStage = rhi::PipelineStage::ComputeShader,
                                              .destinationAccess = rhi::Access::ShaderWrite,
                                              .baseMipLevel = 0,
                                              .mipLevelCount = mipLevels,
                                              .baseArrayLayer = 0,
                                              .layerCount = layers,
                                          });
    };
    const auto endPass = [&encoder](const rhi::ImageAllocation& image, std::uint32_t mipLevels,
                                    std::uint32_t layers) {
        encoder.imageBarrier(image.image, rhi::ImageBarrier{
                                              .oldLayout = rhi::ImageLayout::General,
                                              .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                              .sourceStage = rhi::PipelineStage::ComputeShader,
                                              .sourceAccess = rhi::Access::ShaderWrite,
                                              .destinationStage = rhi::PipelineStage::FragmentShader,
                                              .destinationAccess = rhi::Access::ShaderRead,
                                              .baseMipLevel = 0,
                                              .mipLevelCount = mipLevels,
                                              .baseArrayLayer = 0,
                                              .layerCount = layers,
                                          });
    };
    beginPass(irradianceImage_, 1u, kIblCubemapFaceCount);
    beginPass(prefilteredImage_, prefilterMipLevels_, kIblCubemapFaceCount);
    beginPass(brdfLutImage_, 1u, 1u);
    recordIrradiancePass(encoder);
    recordPrefilterPass(encoder);
    recordBrdfPass(encoder);
    endPass(irradianceImage_, 1u, kIblCubemapFaceCount);
    endPass(prefilteredImage_, prefilterMipLevels_, kIblCubemapFaceCount);
    endPass(brdfLutImage_, 1u, 1u);
}

void IBLProbe::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    if (!ready_) {
        return;
    }

    // pipeline layout이 set layout을 참조하므로 pipeline → set → pool → layout 순서로 정리한다.
    if (irradiancePipeline_.valid()) {
        rhi::destroyComputePipeline(device_, irradiancePipeline_);
        irradiancePipeline_ = {};
    }
    if (prefilterPipeline_.valid()) {
        rhi::destroyComputePipeline(device_, prefilterPipeline_);
        prefilterPipeline_ = {};
    }
    if (brdfLutPipeline_.valid()) {
        rhi::destroyComputePipeline(device_, brdfLutPipeline_);
        brdfLutPipeline_ = {};
    }

    rhi::freeDescriptorSet(device_, pool_, sceneSet_);
    sceneSet_ = {};
    rhi::freeDescriptorSet(device_, pool_, skySet_);
    skySet_ = {};
    for (rhi::DescriptorSet& set : irradianceFaceSets_) {
        if (set.valid()) {
            rhi::freeDescriptorSet(device_, pool_, set);
        }
        set = {};
    }
    for (rhi::DescriptorSet& set : prefilterFaceSets_) {
        if (set.valid()) {
            rhi::freeDescriptorSet(device_, pool_, set);
        }
        set = {};
    }
    prefilterFaceSets_.clear();
    rhi::freeDescriptorSet(device_, pool_, brdfSet_);
    brdfSet_ = {};

    if (pool_.valid()) {
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (sceneLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, sceneLayout_);
        sceneLayout_ = {};
    }
    if (skyLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, skyLayout_);
        skyLayout_ = {};
    }
    if (storageLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, storageLayout_);
        storageLayout_ = {};
    }
    if (iblSampler_.valid()) {
        rhi::destroySampler(device_, iblSampler_);
        iblSampler_ = {};
    }
    if (lutSampler_.valid()) {
        rhi::destroySampler(device_, lutSampler_);
        lutSampler_ = {};
    }
    if (irradianceView_.valid()) {
        rhi::destroyImageView(device_, irradianceView_);
        irradianceView_ = {};
    }
    for (rhi::ImageView& view : irradianceFaceViews_) {
        if (view.valid()) {
            rhi::destroyImageView(device_, view);
        }
        view = {};
    }
    if (prefilteredView_.valid()) {
        rhi::destroyImageView(device_, prefilteredView_);
        prefilteredView_ = {};
    }
    for (rhi::ImageView& view : prefilterFaceViews_) {
        if (view.valid()) {
            rhi::destroyImageView(device_, view);
        }
        view = {};
    }
    prefilterFaceViews_.clear();
    if (brdfLutView_.valid()) {
        rhi::destroyImageView(device_, brdfLutView_);
        brdfLutView_ = {};
    }
    if (irradianceImage_.image.valid()) {
        rhi::destroyImage(device_, irradianceImage_);
        irradianceImage_ = {};
    }
    if (prefilteredImage_.image.valid()) {
        rhi::destroyImage(device_, prefilteredImage_);
        prefilteredImage_ = {};
    }
    if (brdfLutImage_.image.valid()) {
        rhi::destroyImage(device_, brdfLutImage_);
        brdfLutImage_ = {};
    }
    if (irradianceShader_.valid()) {
        rhi::destroyShader(device_, irradianceShader_);
        irradianceShader_ = {};
    }
    if (prefilterShader_.valid()) {
        rhi::destroyShader(device_, prefilterShader_);
        prefilterShader_ = {};
    }
    if (brdfLutShader_.valid()) {
        rhi::destroyShader(device_, brdfLutShader_);
        brdfLutShader_ = {};
    }

    ready_ = false;
    gpuBytes_ = 0;
}

} // namespace nxt::renderer
