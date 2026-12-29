#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/assets/ibl/ibl_probe_data.hpp>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/ibl/ibl_probe.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

struct UploadedImage {
    rhi::ImageAllocation allocation{};
    rhi::ImageView view{};
};

[[nodiscard]]
rhi::BufferAllocation createStaging(const rhi::Device& device, const std::byte* bytes, std::uint64_t byteSize) {
    const rhi::BufferAllocation staging = rhi::createBuffer(
        device, rhi::BufferDesc{
                    .size = byteSize,
                    .usage = rhi::BufferUsage::TransferSrc,
                    .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                });
    auto* mapped =
        static_cast<std::byte*>(rhi::mapMemory(device, staging.memory, 0, static_cast<std::size_t>(byteSize)));
    std::memcpy(mapped, bytes, static_cast<std::size_t>(byteSize));
    rhi::unmapMemory(device, staging.memory);
    return staging;
}

void finishTransfer(const rhi::Device& device, const rhi::CommandBuffer& commandBuffer, const rhi::Fence& fence,
                    const rhi::BufferAllocation& staging) {
    rhi::endCommandBuffer(device, commandBuffer);
    rhi::resetFence(device, fence);
    rhi::submit(device, commandBuffer, fence);
    rhi::waitFence(device, fence);
    rhi::destroyCommandBuffer(device, commandBuffer);
    rhi::destroyFence(device, fence);
    rhi::destroyBuffer(device, staging);
}

[[nodiscard]]
UploadedImage uploadCubemap(const rhi::Device& device, const assets::ibl::IblCubemapData& data) {
    const std::uint32_t levels = (data.mipLevels > 0u) ? data.mipLevels : 1u;
    const std::uint64_t byteSize = static_cast<std::uint64_t>(data.pixels.size()) * sizeof(float);
    const rhi::BufferAllocation staging =
        createStaging(device, reinterpret_cast<const std::byte*>(data.pixels.data()), byteSize);
    const rhi::ImageAllocation image = rhi::createImage(
        device, rhi::ImageDesc{
                    .extent = {data.size, data.size},
                    .format = rhi::Format::R32G32B32A32Sfloat,
                    .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst | rhi::ImageUsage::TransferSrc,
                    .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                    .mipLevels = levels,
                    .arrayLayers = 6,
                    .cubemap = true,
                });
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device);
    const rhi::Fence fence = rhi::createFence(device);
    rhi::beginCommandBuffer(device, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device, commandBuffer);
        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::Undefined,
                                               .newLayout = rhi::ImageLayout::TransferDstOptimal,
                                               .sourceStage = rhi::PipelineStage::TopOfPipe,
                                               .sourceAccess = rhi::Access::None,
                                               .destinationStage = rhi::PipelineStage::Transfer,
                                               .destinationAccess = rhi::Access::TransferWrite,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = levels,
                                               .baseArrayLayer = 0,
                                               .layerCount = 6,
                                           });
        for (std::uint32_t mip = 0; mip < levels; ++mip) {
            const std::uint32_t extent = data.mipExtent(mip);
            for (std::uint32_t face = 0; face < assets::ibl::kCubemapFaceCount; ++face) {
                const std::uint64_t offsetBytes =
                    static_cast<std::uint64_t>(data.mipFaceOffset(mip, face)) * sizeof(float);
                encoder->copyBufferToImage(staging.buffer, image.image,
                                           rhi::BufferImageCopy{
                                               .bufferOffset = offsetBytes,
                                               .bufferRowLength = 0,
                                               .bufferImageHeight = 0,
                                               .mipLevel = mip,
                                               .imageOffset = {},
                                               .imageExtent = {extent, extent},
                                               .baseArrayLayer = face,
                                               .layerCount = 1,
                                           });
            }
        }
        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                               .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                               .sourceStage = rhi::PipelineStage::Transfer,
                                               .sourceAccess = rhi::Access::TransferWrite,
                                               .destinationStage = rhi::PipelineStage::FragmentShader,
                                               .destinationAccess = rhi::Access::ShaderRead,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = levels,
                                               .baseArrayLayer = 0,
                                               .layerCount = 6,
                                           });
    }
    finishTransfer(device, commandBuffer, fence, staging);
    const rhi::ImageView view = rhi::createImageView(device, rhi::ImageViewDesc{
                                                                 .image = image.image,
                                                                 .format = rhi::Format::R32G32B32A32Sfloat,
                                                                 .baseMipLevel = 0,
                                                                 .mipLevelCount = levels,
                                                                 .aspect = rhi::ImageAspect::Color,
                                                                 .baseArrayLayer = 0,
                                                                 .arrayLayerCount = 6,
                                                                 .cubemap = true,
                                                             });
    return UploadedImage{.allocation = image, .view = view};
}

[[nodiscard]]
UploadedImage uploadBrdfLut(const rhi::Device& device, const assets::ibl::IblBrdfLutData& data) {
    const std::uint64_t byteSize = static_cast<std::uint64_t>(data.pixels.size()) * sizeof(float);
    const rhi::BufferAllocation staging =
        createStaging(device, reinterpret_cast<const std::byte*>(data.pixels.data()), byteSize);
    const rhi::ImageAllocation image = rhi::createImage(
        device, rhi::ImageDesc{
                    .extent = {data.size, data.size},
                    .format = rhi::Format::R32G32Sfloat,
                    .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst | rhi::ImageUsage::TransferSrc,
                    .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                    .mipLevels = 1,
                    .arrayLayers = 1,
                    .cubemap = false,
                });
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device);
    const rhi::Fence fence = rhi::createFence(device);
    rhi::beginCommandBuffer(device, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device, commandBuffer);
        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::Undefined,
                                               .newLayout = rhi::ImageLayout::TransferDstOptimal,
                                               .sourceStage = rhi::PipelineStage::TopOfPipe,
                                               .sourceAccess = rhi::Access::None,
                                               .destinationStage = rhi::PipelineStage::Transfer,
                                               .destinationAccess = rhi::Access::TransferWrite,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = 1,
                                               .baseArrayLayer = 0,
                                               .layerCount = 1,
                                           });
        encoder->copyBufferToImage(staging.buffer, image.image,
                                   rhi::BufferImageCopy{
                                       .bufferOffset = 0,
                                       .bufferRowLength = 0,
                                       .bufferImageHeight = 0,
                                       .mipLevel = 0,
                                       .imageOffset = {},
                                       .imageExtent = {data.size, data.size},
                                       .baseArrayLayer = 0,
                                       .layerCount = 1,
                                   });
        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                               .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                               .sourceStage = rhi::PipelineStage::Transfer,
                                               .sourceAccess = rhi::Access::TransferWrite,
                                               .destinationStage = rhi::PipelineStage::FragmentShader,
                                               .destinationAccess = rhi::Access::ShaderRead,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = 1,
                                               .baseArrayLayer = 0,
                                               .layerCount = 1,
                                           });
    }
    finishTransfer(device, commandBuffer, fence, staging);
    const rhi::ImageView view = rhi::createImageView(device, rhi::ImageViewDesc{
                                                                 .image = image.image,
                                                                 .format = rhi::Format::R32G32Sfloat,
                                                                 .baseMipLevel = 0,
                                                                 .mipLevelCount = 1,
                                                                 .aspect = rhi::ImageAspect::Color,
                                                                 .baseArrayLayer = 0,
                                                                 .arrayLayerCount = 1,
                                                                 .cubemap = false,
                                                             });
    return UploadedImage{.allocation = image, .view = view};
}

[[nodiscard]]
assets::ibl::IblCubemapData makeZeroCubemap() {
    assets::ibl::IblCubemapData data;
    data.size = 1;
    data.mipLevels = 1;
    data.pixels.assign(assets::ibl::kCubemapFaceCount * 4u, 0.0f);
    return data;
}

[[nodiscard]]
assets::ibl::IblBrdfLutData makeZeroBrdfLut() {
    assets::ibl::IblBrdfLutData data;
    data.size = 1;
    data.pixels.assign(2u, 0.0f);
    return data;
}

} // namespace

IBLProbe::IBLProbe(const rhi::Device& device, const IBLProbeDesc& desc) : device_{device}, enabled_{desc.enabled} {
    assets::ibl::IblCubemapData irradianceData;
    assets::ibl::IblCubemapData prefilterData;
    assets::ibl::IblBrdfLutData brdfData;
    if (desc.enabled) {
        assets::ibl::IblProbeData data = assets::ibl::generateIblProbeData(assets::ibl::IblProbeSettings{
            .environmentSize = 128,
            .irradianceSize = desc.irradianceSize,
            .prefilterSize = desc.prefilterSize,
            .prefilterMipLevels = desc.prefilterMipLevels,
            .brdfLutSize = desc.brdfLutSize,
            .irradianceSamples = desc.irradianceSamples,
            .prefilterSamples = desc.prefilterSamples,
            .brdfSamples = desc.brdfSamples,
        });
        gpuBytes_ = (static_cast<std::uint64_t>(data.irradiance.pixels.size()) +
                     static_cast<std::uint64_t>(data.prefiltered.pixels.size()) +
                     static_cast<std::uint64_t>(data.brdfLut.pixels.size())) *
                    static_cast<std::uint64_t>(sizeof(float));
        irradianceData = std::move(data.irradiance);
        prefilterData = std::move(data.prefiltered);
        brdfData = std::move(data.brdfLut);
    } else {
        irradianceData = makeZeroCubemap();
        prefilterData = makeZeroCubemap();
        brdfData = makeZeroBrdfLut();
        gpuBytes_ = (static_cast<std::uint64_t>(irradianceData.pixels.size()) +
                     static_cast<std::uint64_t>(prefilterData.pixels.size()) +
                     static_cast<std::uint64_t>(brdfData.pixels.size())) *
                    static_cast<std::uint64_t>(sizeof(float));
    }
    maxPrefilterLod_ = iblMaxPrefilterLod(prefilterData.mipLevels);

    const UploadedImage irradiance = uploadCubemap(device_, irradianceData);
    const UploadedImage prefiltered = uploadCubemap(device_, prefilterData);
    const UploadedImage brdf = uploadBrdfLut(device_, brdfData);
    irradianceImage_ = irradiance.allocation;
    irradianceView_ = irradiance.view;
    prefilteredImage_ = prefiltered.allocation;
    prefilteredView_ = prefiltered.view;
    brdfLutImage_ = brdf.allocation;
    brdfLutView_ = brdf.view;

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
    pool_ = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                   .maxSets = 2,
                                                   .combinedImageSamplers = 4,
                                               });
    sceneSet_ = rhi::allocateDescriptorSet(device_, pool_, sceneLayout_);
    skySet_ = rhi::allocateDescriptorSet(device_, pool_, skyLayout_);

    rhi::updateCombinedImageSampler(device_, sceneSet_, 0, irradianceView_, iblSampler_);
    rhi::updateCombinedImageSampler(device_, sceneSet_, 1, prefilteredView_, iblSampler_);
    rhi::updateCombinedImageSampler(device_, sceneSet_, 2, brdfLutView_, lutSampler_);
    rhi::updateCombinedImageSampler(device_, skySet_, 0, prefilteredView_, iblSampler_);
}

IBLProbe::~IBLProbe() {
    destroy();
}

void IBLProbe::destroy() noexcept {
    if (pool_.valid()) {
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    sceneSet_ = {};
    skySet_ = {};
    if (sceneLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, sceneLayout_);
        sceneLayout_ = {};
    }
    if (skyLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, skyLayout_);
        skyLayout_ = {};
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
    if (prefilteredView_.valid()) {
        rhi::destroyImageView(device_, prefilteredView_);
        prefilteredView_ = {};
    }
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
    gpuBytes_ = 0;
}

} // namespace nxt::renderer
