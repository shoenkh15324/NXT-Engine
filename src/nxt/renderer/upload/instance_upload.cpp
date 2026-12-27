#include <cstring>
#include <limits>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/upload/instance_upload.hpp>

namespace nxt::renderer {

namespace {

[[nodiscard]]
std::uint64_t slotBytesForCapacity(std::uint32_t capacity) noexcept {
    return static_cast<std::uint64_t>(capacity) * kInstanceUploadStride;
}

} // namespace

std::uint32_t planInstanceSlotCapacity(std::uint32_t currentCapacity, std::uint32_t required) noexcept {
    if (required <= currentCapacity) {
        return currentCapacity;
    }

    std::uint64_t next = 1;
    while (next < required) {
        next <<= 1;
    }
    if (next > std::numeric_limits<std::uint32_t>::max()) {
        next = required;
    }
    return static_cast<std::uint32_t>(next);
}

InstanceUploader::InstanceUploader(const rhi::Device& device) noexcept : device_(device) {}

InstanceUploader::~InstanceUploader() {
    destroy();
}

InstanceUploadView InstanceUploader::upload(std::uint32_t frameIndex, std::span<const InstanceData> instances) {
    stats_.uploadedBytes = 0;
    stats_.uploadedInstances = 0;
    stats_.frameSlot = instanceUploadSlot(frameIndex);

    if (instances.empty()) {
        refreshAllocationStats();
        return {};
    }
    if (instances.size() > std::numeric_limits<std::uint32_t>::max()) {
        NXT_LOG_ERROR(Renderer, Passes, "instance upload rejected: count={} exceeds uint32", instances.size());
        refreshAllocationStats();
        return {};
    }

    const std::uint32_t count = static_cast<std::uint32_t>(instances.size());
    Slot& slot = slots_[stats_.frameSlot];

    if (slot.capacity < count) {
        const std::uint32_t capacity = planInstanceSlotCapacity(slot.capacity, count);
        const std::uint64_t bytes = slotBytesForCapacity(capacity);

        // 이 슬롯의 이전 제출은 해당 레인의 fence가 이미 완료됐으므로 여기서
        // 해제·재할당해도 in-flight 데이터를 덮어쓰지 않는다.
        releaseSlot(slot);
        slot.allocation = rhi::createBuffer(device_, rhi::BufferDesc{
                                                         .size = bytes,
                                                         .usage = rhi::BufferUsage::Vertex,
                                                     });
        if (!slot.allocation.buffer.valid()) {
            NXT_LOG_ERROR(Renderer, Passes, "instance buffer allocation failed: slot={} instances={} bytes={}",
                          stats_.frameSlot, capacity, bytes);
            refreshAllocationStats();
            return {};
        }

        slot.mapped = rhi::mapMemory(device_, slot.allocation.memory, 0, bytes);
        if (slot.mapped == nullptr) {
            NXT_LOG_ERROR(Renderer, Passes, "instance buffer map failed: slot={} bytes={}", stats_.frameSlot, bytes);
            rhi::destroyBuffer(device_, slot.allocation);
            slot.allocation = {};
            refreshAllocationStats();
            return {};
        }

        slot.capacity = capacity;
        ++stats_.allocationCount;
        NXT_LOG_INFO(Renderer, Passes, "instance buffer ready: slot={} capacity={} bytes={} allocations={}",
                     stats_.frameSlot, capacity, bytes, stats_.allocationCount);
    }

    const std::uint64_t copyBytes = static_cast<std::uint64_t>(count) * kInstanceUploadStride;
    std::memcpy(slot.mapped, instances.data(), static_cast<std::size_t>(copyBytes));

    stats_.uploadedBytes = copyBytes;
    stats_.uploadedInstances = count;
    refreshAllocationStats();

    return InstanceUploadView{
        .buffer = slot.allocation.buffer,
        .offset = 0,
        .stride = kInstanceUploadStride,
        .count = count,
    };
}

void InstanceUploader::clearFrame(std::uint32_t frameIndex) noexcept {
    stats_.uploadedBytes = 0;
    stats_.uploadedInstances = 0;
    stats_.frameSlot = instanceUploadSlot(frameIndex);
    refreshAllocationStats();
}

void InstanceUploader::reserveAll(std::uint32_t capacity) {
    if (capacity == 0) {
        refreshAllocationStats();
        return;
    }

    for (Slot& slot : slots_) {
        if (slot.capacity >= capacity) {
            continue;
        }
        const std::uint64_t bytes = slotBytesForCapacity(capacity);
        releaseSlot(slot);
        slot.allocation = rhi::createBuffer(device_, rhi::BufferDesc{
                                                         .size = bytes,
                                                         .usage = rhi::BufferUsage::Vertex,
                                                     });
        if (!slot.allocation.buffer.valid()) {
            NXT_LOG_ERROR(Renderer, Passes, "instance buffer reserve failed: capacity={} bytes={}", capacity, bytes);
            refreshAllocationStats();
            return;
        }
        slot.mapped = rhi::mapMemory(device_, slot.allocation.memory, 0, bytes);
        if (slot.mapped == nullptr) {
            NXT_LOG_ERROR(Renderer, Passes, "instance buffer reserve map failed: bytes={}", bytes);
            rhi::destroyBuffer(device_, slot.allocation);
            slot.allocation = {};
            refreshAllocationStats();
            return;
        }
        slot.capacity = capacity;
        ++stats_.allocationCount;
    }
    refreshAllocationStats();
}

void InstanceUploader::destroy() noexcept {
    for (Slot& slot : slots_) {
        releaseSlot(slot);
    }
    stats_ = {};
}

void InstanceUploader::releaseSlot(Slot& slot) noexcept {
    if (slot.mapped != nullptr) {
        rhi::unmapMemory(device_, slot.allocation.memory);
        slot.mapped = nullptr;
    }
    if (slot.allocation.buffer.valid()) {
        rhi::destroyBuffer(device_, slot.allocation);
    }
    slot.allocation = {};
    slot.capacity = 0;
}

void InstanceUploader::refreshAllocationStats() noexcept {
    std::size_t buffers = 0;
    std::uint64_t bytes = 0;
    for (const Slot& slot : slots_) {
        if (slot.allocation.buffer.valid()) {
            ++buffers;
            bytes += slotBytesForCapacity(slot.capacity);
        }
    }
    stats_.bufferCount = buffers;
    stats_.allocatedBytes = bytes;
}

} // namespace nxt::renderer
