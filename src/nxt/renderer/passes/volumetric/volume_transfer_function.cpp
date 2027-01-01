#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/volumetric/volume_transfer_function.hpp>
#include <vector>

namespace nxt::renderer {

namespace {

/// @brief [0,1]으로 자른 값이다.
[[nodiscard]]
float clamp01(float value) noexcept {
    return std::clamp(value, 0.0f, 1.0f);
}

/// @brief LUT 업로드를 동기 제출한다. VolumeTexture::submitOnce와 같은 절차다.
void submitOnce(const rhi::Device& device, const std::function<void(rhi::CommandEncoder&)>& record) {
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
    const float t = static_cast<float>(index) / static_cast<float>(kVolumeTransferLutWidth - 1u);
    switch (preset) {
        case VolumeTransferPreset::BlueRed:
            // 발산(diverging) 매핑: 낮은 밀도가 파랑, 높은 밀도가 빨강이다.
            // 알파는 t² ramp라 구름 가장자리가 부드럽게 투명해진다.
            return {t, 0.0f, 1.0f - t, t * t};
        case VolumeTransferPreset::Blackbody:
            // 흑체 복사 근사: 3t의 채널별 계단으로 검정 → 빨강 → 노랑 → 흰색.
            return {clamp01(t * 3.0f), clamp01((t * 3.0f) - 1.0f), clamp01((t * 3.0f) - 2.0f), t * t};
        case VolumeTransferPreset::Grayscale:
            // 무채색 ramp: 색조 해석 없이 밀도 크기를 그대로 보여 준다.
            return {t, t, t, t * t};
        case VolumeTransferPreset::Texel:
            // 6-B2 원형 보존: 색은 셰이더가 볼륨 텍스처 GBA를 읽는다. 알파만
            // 항등 ramp로 두면 불투명도 배율 곱만으로 6-B2 외관이 그대로 나온다.
            return {t, t, t, t};
    }
    return {0.0f, 0.0f, 0.0f, 0.0f};
}

std::vector<float> makeVolumeTransferLutData() {
    std::vector<float> data(kVolumeTransferLutFloatCount, 0.0f);
    for (std::uint32_t row = 0; row < kVolumeTransferPresetCount; ++row) {
        const VolumeTransferPreset preset = static_cast<VolumeTransferPreset>(row);
        for (std::uint32_t x = 0; x < kVolumeTransferLutWidth; ++x) {
            const std::array<float, 4> texel = transferTexel(preset, x);
            const std::size_t base =
                ((static_cast<std::size_t>(row) * kVolumeTransferLutWidth) + x) * kVolumeTransferChannels;
            for (std::uint32_t channel = 0; channel < kVolumeTransferChannels; ++channel) {
                data[base + channel] = texel[channel];
            }
        }
    }
    return data;
}

VolumeTransferFunction::VolumeTransferFunction(const rhi::Device& device) : device_(device) {
    // 모든 프리셋 행을 하나의 아틀라스에 미리 올린다. 실행 중 전환은 행 선택이라
    // 재업로드·descriptor 갱신이 없다.
    allocation_ =
        rhi::createImage(device_, rhi::ImageDesc{
                                      .extent = {kVolumeTransferLutWidth, kVolumeTransferPresetCount},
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

    uploadLutData();

    NXT_LOG_INFO(Renderer, Texture,
                 "volume transfer function created: presets={} lut={}x{} format=rgba32f "
                 "channels=rgba(color,opacity) gpuBytes={} filter=linear wrap=clampToEdge",
                 kVolumeTransferPresetCount, kVolumeTransferLutWidth, kVolumeTransferPresetCount, memoryBytesFor());
}

VolumeTransferFunction::~VolumeTransferFunction() {
    destroy();
}

void VolumeTransferFunction::uploadLutData() {
    const std::vector<float> data = makeVolumeTransferLutData();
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

    submitOnce(device_, [&](rhi::CommandEncoder& encoder) {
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
                .imageExtent = rhi::Extent3D{kVolumeTransferLutWidth, kVolumeTransferPresetCount, 1},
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

void VolumeTransferFunction::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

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
