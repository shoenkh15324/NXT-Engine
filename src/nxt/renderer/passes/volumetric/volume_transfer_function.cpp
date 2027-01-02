#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/volumetric/volume_transfer_function.hpp>
#include <vector>

namespace nxt::renderer {

namespace {

/// @brief LUT 업로드를 동기 제출한다. VolumeTexture::submitOnce와 같은 절차다.
void submitLutOnce(const rhi::Device& device, const std::function<void(rhi::CommandEncoder&)>& record) {
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device);
    const rhi::Fence fence = rhi::createFence(device);
    rhi::beginCommandBuffer(device, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device, commandBuffer);
        record(*encoder);
    }
    rhi::endCommandBuffer(device, commandBuffer);
    rhi::resetFence(device, fence);
    rhi::submit(device, commandBuffer, fence);
    rhi::waitFence(device, fence);
    rhi::destroyFence(device, fence);
    rhi::destroyCommandBuffer(device, commandBuffer);
}

} // namespace

std::array<float, 4> transferTexel(VolumeTransferPreset preset, std::uint32_t index) noexcept {
    const TransferFunctionModel model = transferFunctionPresetModel(preset);
    const float t = (kVolumeTransferLutWidth > 1u)
                        ? (static_cast<float>(index) / static_cast<float>(kVolumeTransferLutWidth - 1u))
                        : 0.0f;
    const std::array<float, 3> color = colormapTexel(model.colormap, t);
    const float opacity = sampleTransferFunctionOpacity(model, t);
    return {color[0], color[1], color[2], opacity};
}

std::vector<float> makeVolumeTransferLutData() {
    std::vector<float> data(kVolumeTransferPresetAtlasFloatCount, 0.0f);
    for (std::uint32_t row = 0; row < kTransferFunctionPresetCount; ++row) {
        const auto preset = static_cast<TransferFunctionPreset>(row);
        const TransferFunctionLutResult lut = generateTransferFunctionLut(transferFunctionPresetModel(preset));
        NXT_ASSERT_MSG(lut.ok(), "transfer function preset LUT generation failed");
        if (!lut.ok()) {
            continue;
        }
        const std::size_t base =
            static_cast<std::size_t>(row) * kVolumeTransferLutWidth * kVolumeTransferChannels;
        const std::size_t copyCount =
            std::min(lut.lut.texels.size(), static_cast<std::size_t>(kVolumeTransferLutWidth) * kVolumeTransferChannels);
        std::memcpy(data.data() + base, lut.lut.texels.data(), copyCount * sizeof(float));
    }
    return data;
}

VolumeTransferFunction::VolumeTransferFunction(const rhi::Device& device) : device_(device) {
    allocation_ =
        rhi::createImage(device_, rhi::ImageDesc{
                                      .extent = {kVolumeTransferLutWidth, 1u},
                                      .format = format(),
                                      .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst,
                                      .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                      .mipLevels = 1,
                                      .arrayLayers = 1,
                                      .cubemap = false,
                                  });
    view_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                              .image = allocation_.image,
                                              .format = format(),
                                              .baseMipLevel = 0,
                                              .mipLevelCount = 1,
                                              .baseArrayLayer = 0,
                                              .arrayLayerCount = 1,
                                              .cubemap = false,
                                          });
    sampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                                .magFilter = rhi::Filter::Linear,
                                                .minFilter = rhi::Filter::Linear,
                                                .mipmapMode = rhi::MipmapMode::Nearest,
                                                .addressU = rhi::AddressMode::ClampToEdge,
                                                .addressV = rhi::AddressMode::ClampToEdge,
                                            });

    uploadInitialData();

    NXT_LOG_INFO(Renderer, Texture,
                 "volume transfer function created: presets={} lut={}x1 format=rgba32f "
                 "channels=rgba(color,opacity) gpuBytes={} filter=linear wrap=clampToEdge default=blue-red "
                 "hash={:016x}",
                 kTransferFunctionPresetCount, kVolumeTransferLutWidth, memoryBytesFor(),
                 hashTransferFunctionPreset(TransferFunctionPreset::BlueRed));
}

VolumeTransferFunction::~VolumeTransferFunction() {
    destroy();
}

void VolumeTransferFunction::uploadInitialData() {
    const TransferFunctionModel model = transferFunctionPresetModel(TransferFunctionPreset::BlueRed);
    TransferFunctionLutResult generated = generateTransferFunctionLut(model);
    NXT_ASSERT_MSG(generated.ok(), "default transfer function LUT generation failed");
    std::vector<float> data(kVolumeTransferLutFloatCount, 0.0f);
    if (generated.ok() && (generated.lut.texels.size() == data.size())) {
        data = std::move(generated.lut.texels);
    }

    const rhi::BufferAllocation staging = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = kVolumeTransferLutBytes,
                     .usage = rhi::BufferUsage::TransferSrc,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    auto* mapped = static_cast<std::byte*>(
        rhi::mapMemory(device_, staging.memory, 0, static_cast<std::size_t>(kVolumeTransferLutBytes)));
    std::memcpy(mapped, data.data(), static_cast<std::size_t>(kVolumeTransferLutBytes));
    rhi::unmapMemory(device_, staging.memory);

    submitLutOnce(device_, [&](rhi::CommandEncoder& encoder) {
        encoder.imageBarrier(allocation_.image, rhi::ImageBarrier{
                                                    .oldLayout = rhi::ImageLayout::Undefined,
                                                    .newLayout = rhi::ImageLayout::TransferDstOptimal,
                                                    .sourceStage = rhi::PipelineStage::TopOfPipe,
                                                    .sourceAccess = rhi::Access::None,
                                                    .destinationStage = rhi::PipelineStage::Transfer,
                                                    .destinationAccess = rhi::Access::TransferWrite,
                                                    .baseMipLevel = 0,
                                                    .mipLevelCount = 1,
                                                });
        encoder.copyBufferToImage(
            staging.buffer, allocation_.image,
            rhi::BufferImageCopy{
                .bufferOffset = 0,
                .bufferRowLength = 0,
                .bufferImageHeight = 0,
                .mipLevel = 0,
                .imageOffset = rhi::Offset3D{0, 0, 0},
                .imageExtent = rhi::Extent3D{kVolumeTransferLutWidth, 1u, 1u},
                .baseArrayLayer = 0,
                .layerCount = 1,
            });
        encoder.imageBarrier(allocation_.image, rhi::ImageBarrier{
                                                    .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                                    .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                    .sourceStage = rhi::PipelineStage::Transfer,
                                                    .sourceAccess = rhi::Access::TransferWrite,
                                                    .destinationStage = rhi::PipelineStage::FragmentShader,
                                                    .destinationAccess = rhi::Access::ShaderRead,
                                                    .baseMipLevel = 0,
                                                    .mipLevelCount = 1,
                                                });
    });
    rhi::destroyBuffer(device_, staging);
}

bool VolumeTransferFunction::beginUpload(std::uint64_t totalBytes) {
    if (destroyed_ || uploadActive_ || (totalBytes != memoryBytesFor())) {
        return false;
    }
    uploadStaging_ = rhi::createBuffer(device_, rhi::BufferDesc{
                                                    .size = totalBytes,
                                                    .usage = rhi::BufferUsage::TransferSrc,
                                                    .memoryProperty = rhi::MemoryProperty::HostVisible |
                                                                      rhi::MemoryProperty::HostCoherent,
                                                });
    uploadMapped_ = rhi::mapMemory(device_, uploadStaging_.memory, 0, static_cast<std::size_t>(totalBytes));
    uploadTotalBytes_ = totalBytes;
    uploadWrittenBytes_ = 0;
    uploadActive_ = true;
    return true;
}

bool VolumeTransferFunction::appendUpload(std::span<const std::byte> bytes) {
    if (!uploadActive_ || (uploadMapped_ == nullptr)) {
        return false;
    }
    const std::uint64_t remaining = uploadTotalBytes_ - uploadWrittenBytes_;
    if (static_cast<std::uint64_t>(bytes.size()) > remaining) {
        return false;
    }
    if (!bytes.empty()) {
        auto* destination = static_cast<std::byte*>(uploadMapped_) + uploadWrittenBytes_;
        std::memcpy(destination, bytes.data(), bytes.size());
    }
    uploadWrittenBytes_ += static_cast<std::uint64_t>(bytes.size());
    return true;
}

bool VolumeTransferFunction::commitUpload() {
    if (destroyed_ || !uploadComplete() || (uploadMapped_ == nullptr)) {
        return false;
    }
    rhi::unmapMemory(device_, uploadStaging_.memory);
    uploadMapped_ = nullptr;

    // 이전 LUT를 샘플링하는 제출이 끝난 뒤 이미지를 덮어쓴다.
    device_.waitIdle();
    submitLutOnce(device_, [&](rhi::CommandEncoder& encoder) {
        encoder.imageBarrier(allocation_.image, rhi::ImageBarrier{
                                                    .oldLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                    .newLayout = rhi::ImageLayout::TransferDstOptimal,
                                                    .sourceStage = rhi::PipelineStage::FragmentShader,
                                                    .sourceAccess = rhi::Access::ShaderRead,
                                                    .destinationStage = rhi::PipelineStage::Transfer,
                                                    .destinationAccess = rhi::Access::TransferWrite,
                                                    .baseMipLevel = 0,
                                                    .mipLevelCount = 1,
                                                });
        encoder.copyBufferToImage(
            uploadStaging_.buffer, allocation_.image,
            rhi::BufferImageCopy{
                .bufferOffset = 0,
                .bufferRowLength = 0,
                .bufferImageHeight = 0,
                .mipLevel = 0,
                .imageOffset = rhi::Offset3D{0, 0, 0},
                .imageExtent = rhi::Extent3D{kVolumeTransferLutWidth, 1u, 1u},
                .baseArrayLayer = 0,
                .layerCount = 1,
            });
        encoder.imageBarrier(allocation_.image, rhi::ImageBarrier{
                                                    .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                                    .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                    .sourceStage = rhi::PipelineStage::Transfer,
                                                    .sourceAccess = rhi::Access::TransferWrite,
                                                    .destinationStage = rhi::PipelineStage::FragmentShader,
                                                    .destinationAccess = rhi::Access::ShaderRead,
                                                    .baseMipLevel = 0,
                                                    .mipLevelCount = 1,
                                                });
    });
    destroyStaging();
    NXT_LOG_INFO(Renderer, Texture, "volume transfer function updated: lut={}x1 bytes={}",
                 kVolumeTransferLutWidth, memoryBytesFor());
    return true;
}

void VolumeTransferFunction::cancelUpload() noexcept {
    destroyStaging();
}

void VolumeTransferFunction::destroyStaging() noexcept {
    if ((uploadMapped_ != nullptr) && uploadStaging_.buffer.valid()) {
        rhi::unmapMemory(device_, uploadStaging_.memory);
        uploadMapped_ = nullptr;
    }
    if (uploadStaging_.buffer.valid()) {
        rhi::destroyBuffer(device_, uploadStaging_);
        uploadStaging_ = {};
    }
    uploadTotalBytes_ = 0;
    uploadWrittenBytes_ = 0;
    uploadActive_ = false;
}

void VolumeTransferFunction::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    cancelUpload();

    if (view_.valid()) {
        rhi::destroyImageView(device_, view_);
        view_ = {};
    }
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    if (allocation_.image.valid()) {
        rhi::destroyImage(device_, allocation_);
        allocation_ = {};
    }
}

} // namespace nxt::renderer
