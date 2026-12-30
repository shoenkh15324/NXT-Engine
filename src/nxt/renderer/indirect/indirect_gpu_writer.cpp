#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer_internal.hpp>
#include <span>
#include <utility>

namespace nxt::renderer {

namespace {

using namespace indirect_gpu_writer_internal;

struct alignas(16) GpuCullPushConstants {
    math::Mat4 viewProjection{};
    std::uint32_t count{0};
    std::uint32_t cullingEnabled{0};
    std::uint32_t multiIndirect{0};
    std::uint32_t stage{0};
};

static_assert(sizeof(GpuCullPushConstants) == 80, "GpuCullPushConstants는 80바이트여야 한다.");

} // namespace

IndirectGpuWriter::IndirectGpuWriter(const rhi::Device& device, bool enabled, bool gpuCull, bool multiIndirect,
                                     bool verify, std::span<const std::uint32_t> compactShader,
                                     std::span<const std::uint32_t> cullShader)
    : device_(device),
      enabled_(enabled && ((gpuCull || multiIndirect) ? !cullShader.empty() : !compactShader.empty())),
      gpuCull_(gpuCull && enabled_),
      multiIndirect_(multiIndirect && enabled_),
      verify_(verify) {
    const std::array<rhi::DescriptorBinding, 1> recordBindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::VertexFragment, .count = 1},
    }};
    objectRecordLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = recordBindings});
    recordPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = kIndirectBufferFrameSlots,
                                         .storageBuffers = kIndirectBufferFrameSlots});

    if (!enabled_) {
        return;
    }

    if (gpuCull_ || multiIndirect_) {
        cullShader_ = rhi::createShader(device_, cullShader);
        allocateCullResources();
    } else {
        compactShader_ = rhi::createShader(device_, compactShader);
        allocateCompactResources();
    }

    if (verify_) {
        verifyCommandBuffer_ = rhi::createCommandBuffer(device_);
        verifyFence_ = rhi::createFence(device_);
    }
}

IndirectGpuWriter::~IndirectGpuWriter() {
    destroy();
}

void IndirectGpuWriter::destroyMapped(MappedBuffer& buffer) noexcept {
    if (buffer.mapped != nullptr) {
        rhi::unmapMemory(device_, buffer.allocation.memory);
        buffer.mapped = nullptr;
    }
    if (buffer.allocation.buffer.valid()) {
        rhi::destroyBuffer(device_, buffer.allocation);
    }
    buffer = {};
}

void IndirectGpuWriter::allocateCompactResources() {
    const std::array<rhi::DescriptorBinding, 3> bindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 1, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 2, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
    }};
    compactSetLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    compactPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = kIndirectBufferFrameSlots,
                                         .storageBuffers = kIndirectBufferFrameSlots * 3u});
    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        compactSets_[i] = rhi::allocateDescriptorSet(device_, compactPool_, compactSetLayout_);
    }

    const rhi::PushConstantRange pushRange{.stage = rhi::ShaderStage::Compute, .offset = 0, .size = 4};
    const rhi::ComputePipelineDesc pipelineDesc{
        .computeShader = compactShader_,
        .pushConstants = std::span{&pushRange, 1},
        .descriptorSetLayouts = std::span{&compactSetLayout_, 1},
    };
    compactPipeline_ = rhi::createComputePipeline(device_, pipelineDesc);

    const std::uint64_t sourceTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kIndirectSourceSize;
    const std::uint64_t plainTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kPlainStride;
    const std::uint64_t indexedTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kIndexedStride;

    sourceBuffer_.allocation =
        rhi::createBuffer(device_, rhi::BufferDesc{.size = sourceTotal, .usage = rhi::BufferUsage::Storage});
    sourceBuffer_.mapped =
        rhi::mapMemory(device_, sourceBuffer_.allocation.memory, 0, static_cast<std::size_t>(sourceTotal));
    plainBuffer_.allocation = rhi::createBuffer(
        device_, rhi::BufferDesc{.size = plainTotal, .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect});
    plainBuffer_.mapped =
        rhi::mapMemory(device_, plainBuffer_.allocation.memory, 0, static_cast<std::size_t>(plainTotal));
    indexedBuffer_.allocation = rhi::createBuffer(
        device_, rhi::BufferDesc{.size = indexedTotal, .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect});
    indexedBuffer_.mapped =
        rhi::mapMemory(device_, indexedBuffer_.allocation.memory, 0, static_cast<std::size_t>(indexedTotal));

    const std::uint64_t sourceSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectSourceSize;
    const std::uint64_t plainSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kPlainStride;
    const std::uint64_t indexedSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kIndexedStride;
    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        rhi::updateStorageBuffer(device_, compactSets_[i], 0, sourceBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * sourceSlotBytes, sourceSlotBytes);
        rhi::updateStorageBuffer(device_, compactSets_[i], 1, plainBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * plainSlotBytes, plainSlotBytes);
        rhi::updateStorageBuffer(device_, compactSets_[i], 2, indexedBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * indexedSlotBytes, indexedSlotBytes);
    }
}

void IndirectGpuWriter::allocateCullResources() {
    const std::array<rhi::DescriptorBinding, 9> bindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 1, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 2, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 3, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 4, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 5, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 6, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 7, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 8, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
    }};
    cullSetLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    cullPool_ =
        rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{.maxSets = kIndirectBufferFrameSlots,
                                                                   .storageBuffers = kIndirectBufferFrameSlots * 9u});

    const rhi::PushConstantRange pushRange{
        .stage = rhi::ShaderStage::Compute,
        .offset = 0,
        .size = static_cast<std::uint32_t>(sizeof(GpuCullPushConstants)),
    };
    const rhi::ComputePipelineDesc pipelineDesc{
        .computeShader = cullShader_,
        .pushConstants = std::span{&pushRange, 1},
        .descriptorSetLayouts = std::span{&cullSetLayout_, 1},
    };
    cullPipeline_ = rhi::createComputePipeline(device_, pipelineDesc);
}

void IndirectGpuWriter::ensureCullSlot(std::uint32_t slotIndex) const {
    CullSlot& slot = cullSlots_[slotIndex];
    if (slot.allocated) {
        return;
    }

    const auto createMapped = [this](std::uint64_t size, rhi::BufferUsage usage, MappedBuffer& out) {
        out.allocation = rhi::createBuffer(device_, rhi::BufferDesc{.size = size, .usage = usage});
        out.mapped = rhi::mapMemory(device_, out.allocation.memory, 0, static_cast<std::size_t>(size));
    };

    const std::uint64_t sourceBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectCullSourceSize;
    const std::uint64_t plainBytes = static_cast<std::uint64_t>(kMaxSources) * kPlainStride;
    const std::uint64_t indexedBytes = static_cast<std::uint64_t>(kMaxSources) * kIndexedStride;
    const std::uint64_t recordBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectObjectRecordSize;
    const std::uint64_t countBytes = static_cast<std::uint64_t>(kIndirectMultiCountHeader + kMaxSources) * sizeof(std::uint32_t);
    const std::uint64_t segmentBytes = static_cast<std::uint64_t>(kMaxSources) * sizeof(SegmentGpuDesc);
    const std::uint64_t blockSumBytes = static_cast<std::uint64_t>(kMaxSources) * 3u * sizeof(std::uint32_t);
    const std::uint64_t blockOffsetBytes = static_cast<std::uint64_t>(kMaxSources) * sizeof(std::uint32_t);
    const std::uint64_t visibleBytes = static_cast<std::uint64_t>(kMaxSources) * sizeof(std::uint32_t);

    createMapped(sourceBytes, rhi::BufferUsage::Storage, slot.source);
    createMapped(recordBytes, rhi::BufferUsage::Storage, slot.records);
    createMapped(plainBytes, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, slot.sourcePlain);
    createMapped(indexedBytes, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, slot.sourceIndexed);
    createMapped(countBytes, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, slot.counts);
    createMapped(segmentBytes, rhi::BufferUsage::Storage, slot.segmentDescs);
    createMapped(blockSumBytes, rhi::BufferUsage::Storage, slot.blockSums);
    createMapped(blockOffsetBytes, rhi::BufferUsage::Storage, slot.blockOffsets);
    createMapped(visibleBytes, rhi::BufferUsage::Storage, slot.sourceVisible);

    slot.set = rhi::allocateDescriptorSet(device_, cullPool_, cullSetLayout_);
    rhi::updateStorageBuffer(device_, slot.set, 0, slot.source.allocation.buffer, 0, sourceBytes);
    rhi::updateStorageBuffer(device_, slot.set, 1, slot.sourcePlain.allocation.buffer, 0, plainBytes);
    rhi::updateStorageBuffer(device_, slot.set, 2, slot.sourceIndexed.allocation.buffer, 0, indexedBytes);
    rhi::updateStorageBuffer(device_, slot.set, 3, slot.records.allocation.buffer, 0, recordBytes);
    rhi::updateStorageBuffer(device_, slot.set, 4, slot.counts.allocation.buffer, 0, countBytes);
    rhi::updateStorageBuffer(device_, slot.set, 5, slot.segmentDescs.allocation.buffer, 0, segmentBytes);
    rhi::updateStorageBuffer(device_, slot.set, 6, slot.blockSums.allocation.buffer, 0, blockSumBytes);
    rhi::updateStorageBuffer(device_, slot.set, 7, slot.blockOffsets.allocation.buffer, 0, blockOffsetBytes);
    rhi::updateStorageBuffer(device_, slot.set, 8, slot.sourceVisible.allocation.buffer, 0, visibleBytes);
    slot.recordSet = rhi::allocateDescriptorSet(device_, recordPool_, objectRecordLayout_);
    rhi::updateStorageBuffer(device_, slot.recordSet, 0, slot.records.allocation.buffer, 0, recordBytes);
    slot.allocatedBytes = sourceBytes + plainBytes + indexedBytes + recordBytes + countBytes + segmentBytes +
                          blockSumBytes + blockOffsetBytes + visibleBytes;
    slot.allocated = true;
    cullBufferCount_ += 9u;
    cullBufferBytes_ += slot.allocatedBytes;
    cullBufferAllocationCount_ += 9u;
}

void IndirectGpuWriter::destroyCullSlot(CullSlot& slot) noexcept {
    if (!slot.allocated) {
        return;
    }
    cullBufferCount_ -= 9u;
    cullBufferBytes_ -= slot.allocatedBytes;
    slot.allocatedBytes = 0;
    if (slot.recordSet.valid()) {
        rhi::freeDescriptorSet(device_, recordPool_, slot.recordSet);
        slot.recordSet = {};
    }
    if (slot.set.valid()) {
        rhi::freeDescriptorSet(device_, cullPool_, slot.set);
        slot.set = {};
    }
    destroyMapped(slot.source);
    destroyMapped(slot.records);
    destroyMapped(slot.sourcePlain);
    destroyMapped(slot.sourceIndexed);
    destroyMapped(slot.counts);
    destroyMapped(slot.segmentDescs);
    destroyMapped(slot.blockSums);
    destroyMapped(slot.blockOffsets);
    destroyMapped(slot.sourceVisible);
    slot.allocated = false;
}

void IndirectGpuWriter::recordCompact(rhi::CommandEncoder& encoder, std::uint32_t slot,
                                      std::uint32_t count) const {
    encoder.setComputePipeline(compactPipeline_);
    encoder.bindDescriptorSet(compactSets_[slot]);
    encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&count, 1}));
    encoder.dispatch(1, 1, 1);
}

void IndirectGpuWriter::recordCull(rhi::CommandEncoder& encoder, std::uint32_t slot) const {
    const CullSlot& cullSlot = cullSlots_[slot];
    NXT_ASSERT_MSG(cullSlot.allocated, "GPU cull 슬롯이 할당되지 않았다.");
    NXT_ASSERT_MSG(pendingSegmentCount_ > 0u, "GPU cull 구간이 없다.");
    NXT_ASSERT_MSG(pendingMaxBlocksPerSegment_ > 0u, "GPU cull 블록이 없다.");
    GpuCullPushConstants constants{
        .viewProjection = pendingViewProjection_,
        .count = pendingCount_,
        .cullingEnabled = pendingCullingEnabled_ ? 1u : 0u,
        .multiIndirect = multiIndirect_ ? 1u : 0u,
        .stage = 0u,
    };
    encoder.setComputePipeline(cullPipeline_);
    encoder.bindDescriptorSet(cullSlot.set);

    const auto dispatchStage = [&](std::uint32_t stage, std::uint32_t groupCountX, std::uint32_t groupCountY) {
        constants.stage = stage;
        encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
        encoder.dispatch(groupCountX, groupCountY, 1u);
    };

    dispatchStage(0u, pendingMaxBlocksPerSegment_, pendingSegmentCount_);

    const rhi::BufferBarrier computeWriteToRead{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::ComputeShader,
        .destinationAccess = rhi::Access::ShaderRead,
    };
    encoder.bufferBarrier(cullSlot.blockSums.allocation.buffer, computeWriteToRead);
    encoder.bufferBarrier(cullSlot.sourceVisible.allocation.buffer, computeWriteToRead);

    dispatchStage(1u, pendingSegmentCount_, 1u);
    encoder.bufferBarrier(cullSlot.blockOffsets.allocation.buffer, computeWriteToRead);

    dispatchStage(2u, pendingMaxBlocksPerSegment_, pendingSegmentCount_);
}

std::uint32_t IndirectGpuWriter::recordCompute(rhi::CommandEncoder& encoder) const {
    if (!enabled_ || !pendingAsync_ || (pendingSlot_ == kInvalidIndirectSlot)) {
        return 0u;
    }
    std::uint32_t dispatches = 0u;
    if (gpuCull_ || multiIndirect_) {
        recordCull(encoder, pendingSlot_);
        dispatches = 3u;
    } else {
        recordCompact(encoder, pendingSlot_, pendingCount_);
        dispatches = 1u;
    }
    pendingAsync_ = false;
    return dispatches;
}
void IndirectGpuWriter::recordBarrier(rhi::CommandEncoder& encoder) const {
    if (!ready_) {
        return;
    }

    const rhi::BufferBarrier barrier{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::DrawIndirect,
        .destinationAccess = rhi::Access::IndirectCommandRead,
    };

    if (multiIndirect_) {
        if (pendingSlot_ == kInvalidIndirectSlot) {
            return;
        }
        const CullSlot& cullSlot = cullSlots_[pendingSlot_];
        encoder.bufferBarrier(cullSlot.sourcePlain.allocation.buffer, barrier);
        encoder.bufferBarrier(cullSlot.sourceIndexed.allocation.buffer, barrier);
        encoder.bufferBarrier(cullSlot.counts.allocation.buffer, barrier);
        const rhi::BufferBarrier vertexReadBarrier{
            .sourceStage = rhi::PipelineStage::ComputeShader,
            .sourceAccess = rhi::Access::ShaderWrite,
            .destinationStage = rhi::PipelineStage::VertexShader,
            .destinationAccess = rhi::Access::ShaderRead,
        };
        encoder.bufferBarrier(cullSlot.records.allocation.buffer, vertexReadBarrier);
        return;
    }

    if (gpuCull_) {
        if (sourcePlainView_.valid()) {
            encoder.bufferBarrier(sourcePlainView_.buffer, barrier);
        }
        if (sourceIndexedView_.valid()) {
            encoder.bufferBarrier(sourceIndexedView_.buffer, barrier);
        }
        return;
    }

    if (drawView_.valid()) {
        encoder.bufferBarrier(drawView_.buffer, barrier);
    }
    if (indexedDrawView_.valid()) {
        encoder.bufferBarrier(indexedDrawView_.buffer, barrier);
    }
}

void IndirectGpuWriter::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    if (!enabled_) {
        if (recordPool_.valid()) {
            rhi::destroyDescriptorPool(device_, recordPool_);
            recordPool_ = {};
        }
        if (objectRecordLayout_.valid()) {
            rhi::destroyDescriptorSetLayout(device_, objectRecordLayout_);
            objectRecordLayout_ = {};
        }
        return;
    }

    if (verifyFence_.valid()) {
        rhi::destroyFence(device_, verifyFence_);
        verifyFence_ = {};
    }
    if (verifyCommandBuffer_.valid()) {
        rhi::destroyCommandBuffer(device_, verifyCommandBuffer_);
        verifyCommandBuffer_ = {};
    }

    if (gpuCull_ || multiIndirect_) {
        for (CullSlot& slot : cullSlots_) {
            destroyCullSlot(slot);
        }
        if (cullPipeline_.valid()) {
            rhi::destroyComputePipeline(device_, cullPipeline_);
            cullPipeline_ = {};
        }
        if (cullPool_.valid()) {
            rhi::destroyDescriptorPool(device_, cullPool_);
            cullPool_ = {};
        }
        if (cullSetLayout_.valid()) {
            rhi::destroyDescriptorSetLayout(device_, cullSetLayout_);
            cullSetLayout_ = {};
        }
        if (cullShader_.valid()) {
            rhi::destroyShader(device_, cullShader_);
            cullShader_ = {};
        }
    } else {
        for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
            if (compactSets_[i].valid()) {
                rhi::freeDescriptorSet(device_, compactPool_, compactSets_[i]);
                compactSets_[i] = {};
            }
        }
        if (compactPipeline_.valid()) {
            rhi::destroyComputePipeline(device_, compactPipeline_);
            compactPipeline_ = {};
        }
        if (compactPool_.valid()) {
            rhi::destroyDescriptorPool(device_, compactPool_);
            compactPool_ = {};
        }
        if (compactSetLayout_.valid()) {
            rhi::destroyDescriptorSetLayout(device_, compactSetLayout_);
            compactSetLayout_ = {};
        }
        if (compactShader_.valid()) {
            rhi::destroyShader(device_, compactShader_);
            compactShader_ = {};
        }
        destroyMapped(sourceBuffer_);
        destroyMapped(plainBuffer_);
        destroyMapped(indexedBuffer_);
    }

    if (recordPool_.valid()) {
        rhi::destroyDescriptorPool(device_, recordPool_);
        recordPool_ = {};
    }
    if (objectRecordLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, objectRecordLayout_);
        objectRecordLayout_ = {};
    }

    drawView_ = {};
    indexedDrawView_ = {};
    sourcePlainView_ = {};
    sourceIndexedView_ = {};
    multiPlainView_ = {};
    multiIndexedView_ = {};
    multiCountBuffer_ = {};
    multiRecordSet_ = {};
    multiSegments_.clear();
    ready_ = false;
    pendingAsync_ = false;
}

} // namespace nxt::renderer
