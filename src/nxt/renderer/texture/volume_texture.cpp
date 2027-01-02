#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <nxt/core/diagnostics/assert.hpp>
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

VolumeTexel initialVolumeTexel(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t size) noexcept {
    const float cx = (((static_cast<float>(x) + 0.5f) / static_cast<float>(size)) * 2.0f) - 1.0f;
    const float cy = (((static_cast<float>(y) + 0.5f) / static_cast<float>(size)) * 2.0f) - 1.0f;
    const float cz = (((static_cast<float>(z) + 0.5f) / static_cast<float>(size)) * 2.0f) - 1.0f;
    const float distance = std::sqrt((cx * cx) + (cy * cy) + (cz * cz));
    const float radial = std::max(0.0f, 1.0f - distance);

    return VolumeTexel{
        .density = radial * radial,
        .color = std::array<float, 3>{(cx * 0.5f) + 0.5f, (cy * 0.5f) + 0.5f, (cz * 0.5f) + 0.5f},
    };
}

std::vector<float> makeInitialVolumeData(std::uint32_t size) {
    std::vector<float> data(volumeTextureFloatCountFor(size), 0.0f);
    for (std::uint32_t z = 0; z < size; ++z) {
        for (std::uint32_t y = 0; y < size; ++y) {
            for (std::uint32_t x = 0; x < size; ++x) {
                const std::array<float, 4> packed = packVolumeTexel(initialVolumeTexel(x, y, z, size));
                const std::size_t base =
                    (((static_cast<std::size_t>(z) * size) + y) * size + x) * kVolumeTextureChannels;
                for (std::uint32_t channel = 0; channel < kVolumeTextureChannels; ++channel) {
                    data[base + channel] = packed[channel];
                }
            }
        }
    }
    return data;
}

VolumeTexture::VolumeTexture(const rhi::Device& device, std::span<const std::uint32_t> samplerShader,
                             std::uint32_t size)
    : device_(device), size_(clampVolumeTextureSize(size)) {
    if (samplerShader.empty()) {
        NXT_LOG_WARN(Renderer, Texture, "volume sample shader is unavailable; volume texture disabled");
        return;
    }
    samplerShader_.assign(samplerShader.begin(), samplerShader.end());

    allocation_ =
        rhi::createImage(device_, rhi::ImageDesc{
                                      .extent = {.width = size_, .height = size_},
                                      .format = format(),
                                      .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst,
                                      .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                      .mipLevels = 1,
                                      .arrayLayers = 1,
                                      .cubemap = false,
                                      .depth = size_,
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
    createSampleResources();
    ProbeExpectation initialExpected{};
    for (std::uint32_t probe = 0u; probe < kVolumeSampleProbeCount; ++probe) {
        const VolumeProbeTexel texel = volumeProbeTexel(probe, size_);
        initialExpected[probe] = packVolumeTexel(initialVolumeTexel(texel.x, texel.y, texel.z, size_));
    }
    validateSamples(view_, initialExpected);
    enabled_ = true;
    NXT_LOG_INFO(Renderer, Texture,
                 "volume texture created: size={}x{}x{} format=rgba32f channels=rgba(density,color) bytes={} "
                 "filter=linear wrap=clampToEdge",
                 size_, size_, size_, volumeTextureBytesFor(size_));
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
    const std::uint64_t bytes = volumeTextureBytesFor(size_);
    const std::vector<float> data = makeInitialVolumeData(size_);
    const rhi::BufferAllocation staging = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = bytes,
                     .usage = rhi::BufferUsage::TransferSrc,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    auto* mapped =
        static_cast<std::byte*>(rhi::mapMemory(device_, staging.memory, 0, static_cast<std::size_t>(bytes)));
    std::memcpy(mapped, data.data(), static_cast<std::size_t>(bytes));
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
                .imageExtent = rhi::Extent3D{size_, size_, size_},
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

void VolumeTexture::createSampleResources() {
    const rhi::Shader shader = rhi::createShader(device_, samplerShader_);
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
    sampleSetLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    samplePool_ = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                          .maxSets = 1u,
                                                          .combinedImageSamplers = 1u,
                                                          .storageBuffers = 1u,
                                                      });
    sampleSet_ = rhi::allocateDescriptorSet(device_, samplePool_, sampleSetLayout_);

    sampleOutput_ = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = kVolumeSampleOutputBytes,
                     .usage = rhi::BufferUsage::Storage,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    sampleOutputMapped_ =
        rhi::mapMemory(device_, sampleOutput_.memory, 0, static_cast<std::size_t>(kVolumeSampleOutputBytes));
    std::memset(sampleOutputMapped_, 0, static_cast<std::size_t>(kVolumeSampleOutputBytes));
    rhi::updateStorageBuffer(device_, sampleSet_, kVolumeSampleOutputBinding, sampleOutput_.buffer, 0,
                             kVolumeSampleOutputBytes);

    const std::array<rhi::PushConstantRange, 1> pushConstantRanges{{
        rhi::PushConstantRange{
            .stage = rhi::ShaderStage::Compute,
            .offset = 0u,
            .size = static_cast<std::uint32_t>(sizeof(VolumeSamplePushConstants)),
        },
    }};
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{sampleSetLayout_};
    samplePipeline_ = rhi::createComputePipeline(device_, rhi::ComputePipelineDesc{
                                                              .computeShader = shader,
                                                              .pushConstants = pushConstantRanges,
                                                              .descriptorSetLayouts = setLayouts,
                                                          });
    rhi::destroyShader(device_, shader);
}

void VolumeTexture::destroySampleResources() noexcept {
    if (samplePipeline_.valid()) {
        rhi::destroyComputePipeline(device_, samplePipeline_);
        samplePipeline_ = {};
    }
    if (samplePool_.valid()) {
        if (sampleSet_.valid()) {
            rhi::freeDescriptorSet(device_, samplePool_, sampleSet_);
            sampleSet_ = {};
        }
        rhi::destroyDescriptorPool(device_, samplePool_);
        samplePool_ = {};
    }
    if (sampleSetLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, sampleSetLayout_);
        sampleSetLayout_ = {};
    }
    if ((sampleOutputMapped_ != nullptr) && sampleOutput_.buffer.valid()) {
        rhi::unmapMemory(device_, sampleOutput_.memory);
        sampleOutputMapped_ = nullptr;
    }
    if (sampleOutput_.buffer.valid()) {
        rhi::destroyBuffer(device_, sampleOutput_);
        sampleOutput_ = {};
    }
}

void VolumeTexture::validateSamples(rhi::ImageView targetView, const ProbeExpectation& expected) {
    NXT_ASSERT_MSG(samplePipeline_.valid() && sampleSet_.valid() && (sampleOutputMapped_ != nullptr),
                   "volume sample validation resources are missing");
    if (!samplePipeline_.valid() || !sampleSet_.valid() || (sampleOutputMapped_ == nullptr)) {
        return;
    }

    rhi::updateCombinedImageSampler(device_, sampleSet_, kVolumeSampleSamplerBinding, targetView, sampler_);

    const VolumeSamplePushConstants constants{
        .width = size_,
        .height = size_,
        .depth = size_,
        .probeCount = kVolumeSampleProbeCount,
    };
    submitOnce([&](rhi::CommandEncoder& encoder) {
        encoder.setComputePipeline(samplePipeline_);
        encoder.bindDescriptorSet(sampleSet_, kVolumeSampleSet);
        encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
        encoder.dispatch(1u, 1u, 1u);
    });

    const float* observed = static_cast<const float*>(sampleOutputMapped_);
    std::uint32_t matches = 0u;
    std::uint32_t mismatches = 0u;
    float maxDelta = 0.0f;
    for (std::uint32_t probe = 0u; probe < kVolumeSampleProbeCount; ++probe) {
        const VolumeProbeTexel texel = volumeProbeTexel(probe, size_);
        const std::array<float, 4>& expectedValues = expected[probe];
        const std::size_t base = static_cast<std::size_t>(probe) * kVolumeTextureChannels;
        float delta = 0.0f;
        for (std::uint32_t channel = 0u; channel < kVolumeTextureChannels; ++channel) {
            delta = std::max(delta, std::fabs(observed[base + channel] - expectedValues[channel]));
        }
        maxDelta = std::max(maxDelta, delta);
        if (delta <= kVolumeSampleTolerance) {
            ++matches;
        } else {
            ++mismatches;
            NXT_LOG_ERROR(
                Renderer, Texture,
                "volume sample mismatch: probe={} texel=({},{},{}) observed=({:.5f},{:.5f},{:.5f},{:.5f}) "
                "expected=({:.5f},{:.5f},{:.5f},{:.5f}) delta={:.6f}",
                probe, texel.x, texel.y, texel.z, observed[base], observed[base + 1u], observed[base + 2u],
                observed[base + 3u], expectedValues[0], expectedValues[1], expectedValues[2], expectedValues[3],
                delta);
        }
    }

    validationMatches_ = matches;
    validationMismatches_ = mismatches;
    validationMaxDelta_ = maxDelta;

    NXT_LOG_INFO(Renderer, Texture,
                 "volume sample validation: probes={} matched={} mismatched={} maxDelta={:.6f} tolerance={:.6f} "
                 "errors={}",
                 kVolumeSampleProbeCount, matches, mismatches, maxDelta, kVolumeSampleTolerance, mismatches);
}

bool VolumeTexture::beginUpload(std::uint64_t totalBytes) {
    if (!enabled_ || destroyed_ || uploadActive_) {
        return false;
    }
    const std::uint64_t expectedBytes = volumeTextureBytesFor(size_);
    if (totalBytes != expectedBytes) {
        return false;
    }

    uploadStaging_ = rhi::createBuffer(device_, rhi::BufferDesc{
                                                    .size = totalBytes,
                                                    .usage = rhi::BufferUsage::TransferSrc,
                                                    .memoryProperty = rhi::MemoryProperty::HostVisible |
                                                                      rhi::MemoryProperty::HostCoherent,
                                                });
    uploadMapped_ =
        rhi::mapMemory(device_, uploadStaging_.memory, 0, static_cast<std::size_t>(totalBytes));
    uploadTotalBytes_ = totalBytes;
    uploadWrittenBytes_ = 0;
    uploadActive_ = true;
    return true;
}

bool VolumeTexture::appendUpload(std::span<const std::byte> bytes) {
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

bool VolumeTexture::commitUpload() {
    if (!enabled_ || destroyed_ || !uploadComplete() || (uploadMapped_ == nullptr)) {
        return false;
    }

    // 스테이징 CPU 데이터에서 검증 프로브 기대 값을 먼저 읽는다.
    ProbeExpectation expected{};
    const auto* stagedFloats = static_cast<const float*>(uploadMapped_);
    for (std::uint32_t probe = 0u; probe < kVolumeSampleProbeCount; ++probe) {
        const VolumeProbeTexel texel = volumeProbeTexel(probe, size_);
        const std::size_t texelIndex =
            (static_cast<std::size_t>(texel.z) * size_ + texel.y) * size_ + texel.x;
        const std::size_t base = texelIndex * kVolumeTextureChannels;
        for (std::uint32_t channel = 0u; channel < kVolumeTextureChannels; ++channel) {
            expected[probe][channel] = stagedFloats[base + channel];
        }
    }

    rhi::unmapMemory(device_, uploadStaging_.memory);
    uploadMapped_ = nullptr;

    pendingAllocation_ =
        rhi::createImage(device_, rhi::ImageDesc{
                                      .extent = {.width = size_, .height = size_},
                                      .format = format(),
                                      .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferDst,
                                      .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                      .mipLevels = 1,
                                      .arrayLayers = 1,
                                      .cubemap = false,
                                      .depth = size_,
                                      .volume = true,
                                  });
    pendingView_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                     .image = pendingAllocation_.image,
                                                     .format = format(),
                                                     .baseMipLevel = 0,
                                                     .mipLevelCount = 1,
                                                     .baseArrayLayer = 0,
                                                     .arrayLayerCount = 1,
                                                     .cubemap = false,
                                                     .volume = true,
                                                 });

    submitOnce([&](rhi::CommandEncoder& encoder) {
        encoder.imageBarrier(pendingAllocation_.image, rhi::ImageBarrier{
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
            uploadStaging_.buffer, pendingAllocation_.image,
            rhi::BufferImageCopy{
                .bufferOffset = 0,
                .bufferRowLength = 0,
                .bufferImageHeight = 0,
                .mipLevel = 0,
                .imageOffset = rhi::Offset3D{0, 0, 0},
                .imageExtent = rhi::Extent3D{size_, size_, size_},
                .baseArrayLayer = 0,
                .layerCount = 1,
            });
        encoder.imageBarrier(pendingAllocation_.image, rhi::ImageBarrier{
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

    const std::uint32_t previousMatches = validationMatches_;
    const std::uint32_t previousMismatches = validationMismatches_;
    const float previousMaxDelta = validationMaxDelta_;
    validateSamples(pendingView_, expected);
    if (validationMismatches_ != 0u) {
        const std::uint32_t failedMismatches = validationMismatches_;
        validationMatches_ = previousMatches;
        validationMismatches_ = previousMismatches;
        validationMaxDelta_ = previousMaxDelta;
        NXT_LOG_ERROR(Renderer, Texture,
                      "volume upload validation failed: size={}x{}x{} mismatched={}; keeping previous volume",
                      size_, size_, size_, failedMismatches);
        destroyPendingImage();
        destroyStaging();
        return false;
    }

    // 이전 볼륨 view를 참조하는 제출이 끝난 뒤에 이미지·뷰를 바꾼다.
    // 호출자는 반환 후 새 view로 descriptor를 다시 묶는다.
    device_.waitIdle();
    if (view_.valid()) {
        rhi::destroyImageView(device_, view_);
        view_ = {};
    }
    if (allocation_.image.valid()) {
        rhi::destroyImage(device_, allocation_);
        allocation_ = {};
    }
    allocation_ = pendingAllocation_;
    view_ = pendingView_;
    pendingAllocation_ = {};
    pendingView_ = {};
    destroyStaging();

    NXT_LOG_INFO(Renderer, Texture,
                 "volume texture replaced: size={}x{}x{} bytes={} validation=matched={}/{} mismatched={} "
                 "maxDelta={:.6f}",
                 size_, size_, size_, volumeTextureBytesFor(size_), validationMatches_, kVolumeSampleProbeCount,
                 validationMismatches_, validationMaxDelta_);
    return true;
}

void VolumeTexture::cancelUpload() noexcept {
    destroyPendingImage();
    destroyStaging();
}

void VolumeTexture::destroyPendingImage() noexcept {
    if (pendingView_.valid()) {
        rhi::destroyImageView(device_, pendingView_);
        pendingView_ = {};
    }
    if (pendingAllocation_.image.valid()) {
        rhi::destroyImage(device_, pendingAllocation_);
        pendingAllocation_ = {};
    }
}

void VolumeTexture::destroyStaging() noexcept {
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

void VolumeTexture::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

    cancelUpload();
    destroySampleResources();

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
    samplerShader_.clear();
    enabled_ = false;
}

} // namespace nxt::renderer
