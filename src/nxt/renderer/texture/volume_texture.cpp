#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/texture/volume_texture.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace {

struct VolumeSamplePushConstants {
    std::uint32_t width{0};
    std::uint32_t height{0};
    std::uint32_t depth{0};
    std::uint32_t probeCount{0};
};

static_assert(sizeof(VolumeSamplePushConstants) == 16u, "volume sample push constants must be 16 bytes.");

} // namespace

VolumeTexel initialVolumeTexel(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    const float cx = (((static_cast<float>(x) + 0.5f) / static_cast<float>(kVolumeTextureWidth)) * 2.0f) - 1.0f;
    const float cy = (((static_cast<float>(y) + 0.5f) / static_cast<float>(kVolumeTextureHeight)) * 2.0f) - 1.0f;
    const float cz = (((static_cast<float>(z) + 0.5f) / static_cast<float>(kVolumeTextureDepth)) * 2.0f) - 1.0f;
    const float distance = std::sqrt((cx * cx) + (cy * cy) + (cz * cz));
    const float radial = std::max(0.0f, 1.0f - distance);

    return VolumeTexel{
        .density = radial * radial,
        .color = std::array<float, 3>{(cx * 0.5f) + 0.5f, (cy * 0.5f) + 0.5f, (cz * 0.5f) + 0.5f},
    };
}

std::vector<float> makeInitialVolumeData() {
    std::vector<float> data(kVolumeTextureFloatCount, 0.0f);
    for (std::uint32_t z = 0; z < kVolumeTextureDepth; ++z) {
        for (std::uint32_t y = 0; y < kVolumeTextureHeight; ++y) {
            for (std::uint32_t x = 0; x < kVolumeTextureWidth; ++x) {
                const std::array<float, 4> packed = packVolumeTexel(initialVolumeTexel(x, y, z));
                const std::size_t base =
                    (((static_cast<std::size_t>(z) * kVolumeTextureHeight) + y) * kVolumeTextureWidth + x) *
                    kVolumeTextureChannels;
                for (std::uint32_t channel = 0; channel < kVolumeTextureChannels; ++channel) {
                    data[base + channel] = packed[channel];
                }
            }
        }
    }
    return data;
}

VolumeTexture::VolumeTexture(const rhi::Device& device, std::span<const std::uint32_t> samplerShader)
    : device_(device) {
    if (samplerShader.empty()) {
        NXT_LOG_WARN(Renderer, Texture, "volume sample shader is unavailable; volume texture disabled");
        return;
    }

    allocation_ =
        rhi::createImage(device_, rhi::ImageDesc{
                                      .extent = {.width = kVolumeTextureWidth, .height = kVolumeTextureHeight},
                                      .format = format(),
                                      .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst,
                                      .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                      .mipLevels = 1,
                                      .arrayLayers = 1,
                                      .cubemap = false,
                                      .depth = kVolumeTextureDepth,
                                      .volume = true,
                                  });
    view_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                              .image = allocation_.image,
                                              .format = format(),
                                              .baseMipLevel = 0,
                                              .mipLevelCount = 1,
                                              .baseArrayLayer = 0,
                                              .arrayLayerCount = 1,
                                              .cubemap = false,
                                              .volume = true,
                                          });
    sampler_ = rhi::createSampler(device_, volumeSamplerDesc());

    uploadInitialData();
    validateSamples(samplerShader);
    enabled_ = true;
    NXT_LOG_INFO(Renderer, Texture,
                 "volume texture created: size={}x{}x{} format=rgba32f channels=rgba(density,color) bytes={} "
                 "filter=linear wrap=clampToEdge",
                 kVolumeTextureWidth, kVolumeTextureHeight, kVolumeTextureDepth, kVolumeTextureBytes);
}

VolumeTexture::~VolumeTexture() {
    destroy();
}

void VolumeTexture::submitOnce(const std::function<void(rhi::CommandEncoder&)>& record) {
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_);
    const rhi::Fence fence = rhi::createFence(device_);
    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);
        record(*encoder);
    }
    rhi::endCommandBuffer(device_, commandBuffer);
    rhi::resetFence(device_, fence);
    rhi::submit(device_, commandBuffer, fence);
    rhi::waitFence(device_, fence);
    rhi::destroyFence(device_, fence);
    rhi::destroyCommandBuffer(device_, commandBuffer);
}

void VolumeTexture::uploadInitialData() {
    const std::vector<float> data = makeInitialVolumeData();
    const rhi::BufferAllocation staging = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = kVolumeTextureBytes,
                     .usage = rhi::BufferUsage::TransferSrc,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    auto* mapped = static_cast<std::byte*>(
        rhi::mapMemory(device_, staging.memory, 0, static_cast<std::size_t>(kVolumeTextureBytes)));
    std::memcpy(mapped, data.data(), static_cast<std::size_t>(kVolumeTextureBytes));
    rhi::unmapMemory(device_, staging.memory);

    submitOnce([&](rhi::CommandEncoder& encoder) {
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
                .imageExtent = rhi::Extent3D{kVolumeTextureWidth, kVolumeTextureHeight, kVolumeTextureDepth},
                .baseArrayLayer = 0,
                .layerCount = 1,
            });
        encoder.imageBarrier(allocation_.image, rhi::ImageBarrier{
                                                    .oldLayout = rhi::ImageLayout::TransferDstOptimal,
                                                    .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                    .sourceStage = rhi::PipelineStage::Transfer,
                                                    .sourceAccess = rhi::Access::TransferWrite,
                                                    .destinationStage = rhi::PipelineStage::ComputeShader,
                                                    .destinationAccess = rhi::Access::ShaderRead,
                                                    .baseMipLevel = 0,
                                                    .mipLevelCount = 1,
                                                });
    });
    rhi::destroyBuffer(device_, staging);
}

void VolumeTexture::validateSamples(std::span<const std::uint32_t> sampleShader) {
    const rhi::Shader shader = rhi::createShader(device_, sampleShader);
    const std::array<rhi::DescriptorBinding, 2> bindings{{
        {.binding = kVolumeSampleSamplerBinding,
         .type = rhi::DescriptorType::CombinedImageSampler,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
        {.binding = kVolumeSampleOutputBinding,
         .type = rhi::DescriptorType::StorageBuffer,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
    }};
    const rhi::DescriptorSetLayout setLayout =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    const rhi::DescriptorPool pool = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                                            .maxSets = 1u,
                                                                            .combinedImageSamplers = 1u,
                                                                            .storageBuffers = 1u,
                                                                        });
    const rhi::DescriptorSet set = rhi::allocateDescriptorSet(device_, pool, setLayout);

    const rhi::BufferAllocation output = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = kVolumeSampleOutputBytes,
                     .usage = rhi::BufferUsage::Storage,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    void* mapped = rhi::mapMemory(device_, output.memory, 0, static_cast<std::size_t>(kVolumeSampleOutputBytes));
    std::memset(mapped, 0, static_cast<std::size_t>(kVolumeSampleOutputBytes));

    rhi::updateCombinedImageSampler(device_, set, kVolumeSampleSamplerBinding, view_, sampler_);
    rhi::updateStorageBuffer(device_, set, kVolumeSampleOutputBinding, output.buffer, 0, kVolumeSampleOutputBytes);

    const std::array<rhi::PushConstantRange, 1> pushConstantRanges{{
        rhi::PushConstantRange{
            .stage = rhi::ShaderStage::Compute,
            .offset = 0u,
            .size = static_cast<std::uint32_t>(sizeof(VolumeSamplePushConstants)),
        },
    }};
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{setLayout};
    const rhi::ComputePipeline pipeline = rhi::createComputePipeline(device_, rhi::ComputePipelineDesc{
                                                                                  .computeShader = shader,
                                                                                  .pushConstants = pushConstantRanges,
                                                                                  .descriptorSetLayouts = setLayouts,
                                                                              });

    const VolumeSamplePushConstants constants{
        .width = kVolumeTextureWidth,
        .height = kVolumeTextureHeight,
        .depth = kVolumeTextureDepth,
        .probeCount = kVolumeSampleProbeCount,
    };
    submitOnce([&](rhi::CommandEncoder& encoder) {
        encoder.setComputePipeline(pipeline);
        encoder.bindDescriptorSet(set, kVolumeSampleSet);
        encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
        encoder.dispatch(1u, 1u, 1u);
    });

    const float* observed = static_cast<const float*>(mapped);
    std::uint32_t matches = 0u;
    std::uint32_t mismatches = 0u;
    float maxDelta = 0.0f;
    for (std::uint32_t probe = 0u; probe < kVolumeSampleProbeCount; ++probe) {
        const VolumeProbeTexel texel = volumeProbeTexel(probe);
        const std::array<float, 4> expected = packVolumeTexel(initialVolumeTexel(texel.x, texel.y, texel.z));
        const std::size_t base = static_cast<std::size_t>(probe) * kVolumeTextureChannels;
        float delta = 0.0f;
        for (std::uint32_t channel = 0u; channel < kVolumeTextureChannels; ++channel) {
            delta = std::max(delta, std::fabs(observed[base + channel] - expected[channel]));
        }
        maxDelta = std::max(maxDelta, delta);
        if (delta <= kVolumeSampleTolerance) {
            ++matches;
        } else {
            ++mismatches;
            NXT_LOG_ERROR(Renderer, Texture,
                          "volume sample mismatch: probe={} texel=({},{},{}) observed=({:.5f},{:.5f},{:.5f},{:.5f}) "
                          "expected=({:.5f},{:.5f},{:.5f},{:.5f}) delta={:.6f}",
                          probe, texel.x, texel.y, texel.z, observed[base], observed[base + 1u], observed[base + 2u],
                          observed[base + 3u], expected[0], expected[1], expected[2], expected[3], delta);
        }
    }

    validationMatches_ = matches;
    validationMismatches_ = mismatches;
    validationMaxDelta_ = maxDelta;

    rhi::unmapMemory(device_, output.memory);
    rhi::destroyComputePipeline(device_, pipeline);
    rhi::freeDescriptorSet(device_, pool, set);
    rhi::destroyDescriptorPool(device_, pool);
    rhi::destroyDescriptorSetLayout(device_, setLayout);
    rhi::destroyBuffer(device_, output);
    rhi::destroyShader(device_, shader);

    NXT_LOG_INFO(Renderer, Texture,
                 "volume sample validation: probes={} matched={} mismatched={} maxDelta={:.6f} tolerance={:.6f} "
                 "errors={}",
                 kVolumeSampleProbeCount, matches, mismatches, maxDelta, kVolumeSampleTolerance, mismatches);
}

void VolumeTexture::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

    // 검증용 descriptor set은 생성 안에서 이미 해제했다. 여기에는 장수 자원만 남는다.
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    if (view_.valid()) {
        rhi::destroyImageView(device_, view_);
        view_ = {};
    }
    if (allocation_.image.valid()) {
        rhi::destroyImage(device_, allocation_);
        allocation_ = {};
    }
    enabled_ = false;
}

} // namespace nxt::renderer
