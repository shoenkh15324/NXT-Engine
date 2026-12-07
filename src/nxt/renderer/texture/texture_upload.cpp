#include <cstring>
#include <limits>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if ((a != 0) && (b > std::numeric_limits<std::uint64_t>::max() / a)) {
        return false;
    }
    out = a * b;
    return true;
}

bool isSupportedFormat(rhi::Format format) noexcept {
    return (format == rhi::Format::R8G8B8A8Srgb) || (format == rhi::Format::R8G8B8A8Unorm);
}

constexpr std::uint64_t mipChainBytes(std::uint32_t width, std::uint32_t height) noexcept {
    std::uint64_t total = 0;
    const std::uint32_t levels = mipLevelCount(width, height);
    for (std::uint32_t level = 0; level < levels; ++level) {
        total += static_cast<std::uint64_t>(
            mipExtent(width, level) * static_cast<std::uint64_t>(mipExtent(height, level)) * kTextureBytesPerPixel);
    }
    return total;
}

} // namespace

TextureUploadPlan planTextureUpload(const TextureUploadData& data, std::uint64_t byteLimit) {
    TextureUploadPlan plan;

    if ((data.width == 0) || (data.height == 0)) {
        plan.error = TextureUploadError::InvalidExtent;
        return plan;
    }
    if (!isSupportedFormat(data.format)) {
        plan.error = TextureUploadError::UnsupportedFormat;
        return plan;
    }
    if (data.pixels.empty()) {
        plan.error = TextureUploadError::EmptyPixels;
        return plan;
    }

    std::uint64_t pixelCount = 0;
    if (!checkedMul(data.width, data.height, pixelCount)) {
        plan.error = TextureUploadError::SizeOverflow;
        return plan;
    }

    std::uint64_t mip0Bytes = 0;
    if (!checkedMul(pixelCount, kTextureBytesPerPixel, mip0Bytes)) {
        plan.error = TextureUploadError::SizeOverflow;
        return plan;
    }

    if (static_cast<std::uint64_t>(data.pixels.size()) != mip0Bytes) {
        plan.error = TextureUploadError::PixelSizeMismatch;
        return plan;
    }
    if (mip0Bytes > byteLimit) {
        plan.error = TextureUploadError::ByteLimitExceeded;
        return plan;
    }

    plan.width = data.width;
    plan.height = data.height;
    plan.mipLevels = mipLevelCount(data.width, data.height);
    plan.mip0Bytes = mip0Bytes;
    plan.gpuBytes = mipChainBytes(data.width, data.height);
    plan.stagingBytes = mip0Bytes;
    return plan;
}

void GpuTexture::destroy(const rhi::Device& device) noexcept {
    if (view.valid()) {
        rhi::destroyImageView(device, view);
        view = {};
    }
    if (image.image.valid()) {
        rhi::destroyImage(device, image);
        image = {};
    }

    format = rhi::Format::Undefined;
    width = 0;
    height = 0;
    mipLevels = 0;
    gpuBytes = 0;
}

TextureUploader::TextureUploader(const rhi::Device& device, TextureUploadLimits limits)
    : device_{device}, limits_{limits} {
    NXT_ASSERT_MSG(limits_.bytesPerUpload > 0, "텍스처 업로드 바이트 상한은 1 이상이어야 한다.");

    NXT_LOG_DEBUG(Renderer, Texture, "texture uploader created: bytesPerUpload={}", limits_.bytesPerUpload);
}

TextureUploader::~TextureUploader() = default;

std::optional<GpuTexture> TextureUploader::upload(const TextureUploadData& data) {
    const TextureUploadPlan plan = planTextureUpload(data, limits_.bytesPerUpload);
    if (!plan.ok()) {
        NXT_LOG_ERROR(Renderer, Texture, "texture upload rejected: error={} size={}x{} format={} bytes={}",
                      static_cast<int>(plan.error), data.width, data.height, static_cast<int>(data.format),
                      data.pixels.size());
        return std::nullopt;
    }

    if ((plan.mipLevels > 1) && !rhi::supportsLinearBlit(device_, data.format)) {
        NXT_LOG_ERROR(Renderer, Texture,
                      "mipmap generation unsupported: format={} size={}x{} levels={} (linear blit required)",
                      static_cast<int>(data.format), plan.width, plan.height, plan.mipLevels);
        return std::nullopt;
    }

    rhi::ImageUsage usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst;
    if (plan.mipLevels > 1) {
        usage |= rhi::ImageUsage::TransferDst;
    }

    const rhi::ImageAllocation image = rhi::createImage(device_, rhi::ImageDesc{
                                                                     .extent = {plan.width, plan.height},
                                                                     .format = data.format,
                                                                     .usage = usage,
                                                                     .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                                                     .mipLevels = plan.mipLevels,
                                                                 });

    // 스테이징은 CPU가 채우고 GPU가 읽는 유일한 사본이다. fence가 신호되기 전에는
    // 해제하지 않는다.
    const rhi::BufferAllocation staging = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = plan.stagingBytes,
                     .usage = rhi::BufferUsage::TransferSrc,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });

    auto* mapped =
        static_cast<std::byte*>(rhi::mapMemory(device_, staging.memory, 0, static_cast<std::size_t>(plan.mip0Bytes)));
    std::memcpy(mapped, data.pixels.data(), static_cast<std::size_t>(plan.mip0Bytes));
    rhi::unmapMemory(device_, staging.memory);

    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_);
    const rhi::Fence fence = rhi::createFence(device_);

    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);

        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::Undefined,
                                               .newLayout = rhi::ImageLayout::TransferDstOptimal,
                                               .sourceStage = rhi::PipelineStage::TopOfPipe,
                                               .sourceAccess = rhi::Access::None,
                                               .destinationStage = rhi::PipelineStage::Transfer,
                                               .destinationAccess = rhi::Access::TransferWrite,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = 1,
                                           });

        encoder->copyBufferToImage(staging.buffer, image.image,
                                   rhi::BufferImageCopy{
                                       .bufferOffset = 0,
                                       .bufferRowLength = 0,
                                       .bufferImageHeight = 0,
                                       .mipLevel = 0,
                                       .imageOffset = {},
                                       .imageExtent = {plan.width, plan.height},
                                   });

        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                               .newLayout = rhi::ImageLayout::TransferSrcOptimal,
                                               .sourceStage = rhi::PipelineStage::Transfer,
                                               .sourceAccess = rhi::Access::TransferWrite,
                                               .destinationStage = rhi::PipelineStage::Transfer,
                                               .destinationAccess = rhi::Access::TransferRead,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = 1,
                                           });

        std::uint32_t sourceWidth = plan.width;
        std::uint32_t sourceHeight = plan.height;
        for (std::uint32_t level = 1; level < plan.mipLevels; ++level) {
            const std::uint32_t destinationWidth = mipExtent(plan.width, level);
            const std::uint32_t destinationHeight = mipExtent(plan.height, level);

            encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                                   .oldLayout = rhi::ImageLayout::Undefined,
                                                   .newLayout = rhi::ImageLayout::TransferDstOptimal,
                                                   .sourceStage = rhi::PipelineStage::TopOfPipe,
                                                   .sourceAccess = rhi::Access::None,
                                                   .destinationStage = rhi::PipelineStage::Transfer,
                                                   .destinationAccess = rhi::Access::TransferWrite,
                                                   .baseMipLevel = level,
                                                   .mipLevelCount = 1,
                                               });

            encoder->blitImage(rhi::ImageBlit{
                .source = image.image,
                .sourceLayout = rhi::ImageLayout::TransferSrcOptimal,
                .sourceMipLevel = level - 1,
                .sourceExtent = {sourceWidth, sourceHeight},
                .destination = image.image,
                .destinationLayout = rhi::ImageLayout::TransferDstOptimal,
                .destinationMipLevel = level,
                .destinationExtent = {destinationWidth, destinationHeight},
            });

            encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                                   .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                                   .newLayout = rhi::ImageLayout::TransferSrcOptimal,
                                                   .sourceStage = rhi::PipelineStage::Transfer,
                                                   .sourceAccess = rhi::Access::TransferWrite,
                                                   .destinationStage = rhi::PipelineStage::Transfer,
                                                   .destinationAccess = rhi::Access::TransferRead,
                                                   .baseMipLevel = level,
                                                   .mipLevelCount = 1,
                                               });

            sourceWidth = destinationWidth;
            sourceHeight = destinationHeight;
        }

        // 모든 밉은 마지막에 TransferSrcOptimal이다. 한 barrier로 전체 밉을
        // 세이더 일기 layout으로 넘긴다. 2-B3의 descriptor가 이 상태를 전제한다.
        encoder->imageBarrier(image.image, rhi::ImageBarrier{
                                               .oldLayout = rhi::ImageLayout::TransferSrcOptimal,
                                               .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                               .sourceStage = rhi::PipelineStage::Transfer,
                                               .sourceAccess = rhi::Access::TransferRead,
                                               .destinationStage = rhi::PipelineStage::FragmentShader,
                                               .destinationAccess = rhi::Access::ShaderRead,
                                               .baseMipLevel = 0,
                                               .mipLevelCount = plan.mipLevels,
                                           });
    }
    rhi::endCommandBuffer(device_, commandBuffer);

    rhi::resetFence(device_, fence);
    rhi::submit(device_, commandBuffer, fence);
    rhi::waitFence(device_, fence);

    // fence가 신호됐으므로 staging과 업로드 command buffer를 안전하게 버린다.
    rhi::destroyCommandBuffer(device_, commandBuffer);
    rhi::destroyFence(device_, fence);
    rhi::destroyBuffer(device_, staging);

    const rhi::ImageView view = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                                  .image = image.image,
                                                                  .format = data.format,
                                                                  .baseMipLevel = 0,
                                                                  .mipLevelCount = plan.mipLevels,
                                                              });

    NXT_LOG_DEBUG(Renderer, Texture, "texture uploaded: size={}x{} mips={} format={} stagingBytes={} gpuBytes={}",
                  plan.width, plan.height, plan.mipLevels, static_cast<int>(data.format), plan.stagingBytes,
                  plan.gpuBytes);

    GpuTexture texture;
    texture.image = image;
    texture.view = view;
    texture.format = data.format;
    texture.width = plan.width;
    texture.height = plan.height;
    texture.mipLevels = plan.mipLevels;
    texture.gpuBytes = plan.gpuBytes;
    return texture;
}

} // namespace nxt::renderer
