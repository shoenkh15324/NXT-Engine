#include <cstring>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/indirect/indirect_buffer.hpp>

namespace nxt::renderer {

IndirectBuffer::IndirectBuffer(const IndirectBufferDesc& desc) {
    if (!desc.enabled || (desc.frameSlots == 0) || (desc.maxDrawsPerFrame == 0)) {
        return;
    }

    enabled_ = true;
    mode_ = desc.mode;
    frameSlots_ = desc.frameSlots;
    maxDrawsPerFrame_ = desc.maxDrawsPerFrame;
    stride_ = indirectDrawCommandSize(desc.mode);
    slotBytes_ = static_cast<std::uint64_t>(maxDrawsPerFrame_) * stride_;
    slots_.resize(frameSlots_);
}

IndirectBufferError IndirectBuffer::record(std::uint32_t frameIndex, std::span<const IndirectDrawCommand> commands) {
    if (!enabled_) {
        return IndirectBufferError::Unsupported;
    }
    if (mode_ != IndirectDrawMode::NonIndexed) {
        return IndirectBufferError::ModeMismatch;
    }
    return recordRaw(frameIndex, commands.data(), commands.size());
}

IndirectBufferError IndirectBuffer::recordIndexed(std::uint32_t frameIndex,
                                                  std::span<const IndirectIndexedDrawCommand> commands) {
    if (!enabled_) {
        return IndirectBufferError::Unsupported;
    }
    if (mode_ != IndirectDrawMode::Indexed) {
        return IndirectBufferError::ModeMismatch;
    }
    return recordRaw(frameIndex, commands.data(), commands.size());
}

IndirectBufferError IndirectBuffer::recordRaw(std::uint32_t frameIndex, const void* data, std::size_t count) {
    if (!enabled_) {
        return IndirectBufferError::Unsupported;
    }
    if (count > maxDrawsPerFrame_) {
        return IndirectBufferError::CapacityExceeded;
    }

    const std::uint32_t slotIndex = indirectBufferSlot(frameIndex, frameSlots_);
    if (slotIndex == kInvalidIndirectSlot) {
        return IndirectBufferError::Unsupported;
    }

    Slot& slot = slots_[slotIndex];
    if (count == 0) {
        slot.count = 0;
        recordedDraws_ = 0;
        recordedBytes_ = 0;
        return IndirectBufferError::None;
    }

    ensureSlot(slotIndex);

    const std::uint64_t byteCount = static_cast<std::uint64_t>(count) * stride_;
    if (data != nullptr) {
        std::memcpy(slot.storage.data(), data, static_cast<std::size_t>(byteCount));
    }
    slot.count = static_cast<std::uint32_t>(count);
    recordedDraws_ = slot.count;
    recordedBytes_ = byteCount;
    return IndirectBufferError::None;
}

IndirectBufferView IndirectBuffer::viewFor(std::uint32_t frameIndex) const noexcept {
    if (!enabled_) {
        return {};
    }

    const std::uint32_t slotIndex = indirectBufferSlot(frameIndex, frameSlots_);
    if (slotIndex == kInvalidIndirectSlot) {
        return {};
    }

    const Slot& slot = slots_[slotIndex];

    IndirectBufferView view{};
    view.frameSlot = slotIndex;
    view.byteOffset = static_cast<std::uint64_t>(slotIndex) * slotBytes_;
    view.stride = stride_;
    view.mode = mode_;
    if ((slot.count == 0) || slot.storage.empty()) {
        return view;
    }

    const std::size_t byteCount = static_cast<std::size_t>(slot.count) * stride_;
    view.count = slot.count;
    view.bytes = std::span<const std::byte>(slot.storage.data(), byteCount);
    return view;
}

void IndirectBuffer::clearFrame(std::uint32_t frameIndex) noexcept {
    if (!enabled_) {
        return;
    }

    const std::uint32_t slotIndex = indirectBufferSlot(frameIndex, frameSlots_);
    if (slotIndex == kInvalidIndirectSlot) {
        return;
    }

    slots_[slotIndex].count = 0;
    recordedDraws_ = 0;
    recordedBytes_ = 0;
}

void IndirectBuffer::clear() noexcept {
    for (Slot& slot : slots_) {
        std::vector<std::byte>().swap(slot.storage);
        slot.count = 0;
    }
    allocationCount_ = 0;
    recordedDraws_ = 0;
    recordedBytes_ = 0;
}

IndirectBufferStats IndirectBuffer::stats() const noexcept {
    IndirectBufferStats result{};
    result.enabled = enabled_;
    if (!enabled_) {
        return result;
    }

    result.frameSlots = frameSlots_;
    result.maxDrawsPerFrame = maxDrawsPerFrame_;
    result.stride = stride_;
    result.slotBytes = slotBytes_;
    result.allocationCount = allocationCount_;
    result.recordedDraws = recordedDraws_;
    result.recordedBytes = recordedBytes_;

    for (const Slot& slot : slots_) {
        if (!slot.storage.empty()) {
            ++result.allocatedSlots;
            result.memoryBytes += slot.storage.size();
        }
    }
    return result;
}

void IndirectBuffer::ensureSlot(std::uint32_t slotIndex) {
    Slot& slot = slots_[slotIndex];
    if (slot.storage.size() == slotBytes_) {
        return;
    }

    slot.storage.resize(static_cast<std::size_t>(slotBytes_));
    slot.count = 0;
    ++allocationCount_;
}

IndirectBufferDesc makeIndirectBufferDesc(const ::nxt::graphics::rhi::DeviceFeatures& features, IndirectDrawMode mode,
                                          std::uint32_t frameSlots, std::uint32_t maxDrawsPerFrame) noexcept {
    if (!features.drawIndirect) {
        IndirectBufferDesc disabled{};
        disabled.enabled = false;
        disabled.frameSlots = 0;
        disabled.maxDrawsPerFrame = 0;
        disabled.mode = IndirectDrawMode::NonIndexed;
        return disabled;
    }

    IndirectBufferDesc desc{};
    desc.enabled = true;
    desc.frameSlots = frameSlots;
    desc.maxDrawsPerFrame = maxDrawsPerFrame;
    desc.mode = mode;
    return desc;
}

IndirectBufferUploader::IndirectBufferUploader(const rhi::Device& device, const IndirectBufferDesc& desc) noexcept
    : device_(device), desc_(desc) {
    if (!desc.enabled || (desc.frameSlots == 0) || (desc.maxDrawsPerFrame == 0)) {
        return;
    }

    enabled_ = true;
    stride_ = indirectDrawCommandSize(desc.mode);
    slotBytes_ = static_cast<std::uint64_t>(desc.maxDrawsPerFrame) * stride_;
    totalBytes_ = static_cast<std::uint64_t>(desc.frameSlots) * slotBytes_;
}

IndirectBufferUploader::~IndirectBufferUploader() {
    destroy();
}

IndirectGpuView IndirectBufferUploader::upload(std::uint32_t frameIndex, const IndirectBuffer& buffer) {
    stats_.frameSlot = indirectBufferSlot(frameIndex, enabled_ ? desc_.frameSlots : 0u);
    stats_.uploadedDraws = 0;
    stats_.uploadedBytes = 0;

    if (!enabled_ || !buffer.enabled() || (buffer.mode() != desc_.mode)) {
        refreshAllocationStats();
        return {};
    }

    const IndirectBufferView view = buffer.viewFor(frameIndex);
    if (!view.valid()) {
        refreshAllocationStats();
        return {};
    }
    if ((view.mode != desc_.mode) || (view.stride != stride_)) {
        NXT_LOG_ERROR(Renderer, None, "indirect upload rejected: mode/stride mismatch viewStride={} stride={}",
                      view.stride, stride_);
        refreshAllocationStats();
        return {};
    }

    if (!ensureAllocation()) {
        refreshAllocationStats();
        return {};
    }

    const std::uint64_t endByte = view.byteOffset + static_cast<std::uint64_t>(view.bytes.size());
    if (endByte > totalBytes_) {
        NXT_LOG_ERROR(Renderer, None, "indirect upload range exceeds GPU buffer: offset={} bytes={} total={}",
                      view.byteOffset, view.bytes.size(), totalBytes_);
        refreshAllocationStats();
        return {};
    }

    auto* destination = static_cast<std::byte*>(mapped_) + view.byteOffset;
    std::memcpy(destination, view.bytes.data(), view.bytes.size());

    stats_.uploadedDraws = view.count;
    stats_.uploadedBytes = static_cast<std::uint64_t>(view.bytes.size());
    refreshAllocationStats();

    return IndirectGpuView{
        .buffer = allocation_.buffer,
        .byteOffset = view.byteOffset,
        .stride = view.stride,
        .count = view.count,
        .mode = view.mode,
    };
}

void IndirectBufferUploader::clearFrame(std::uint32_t frameIndex) noexcept {
    stats_.frameSlot = indirectBufferSlot(frameIndex, enabled_ ? desc_.frameSlots : 0u);
    stats_.uploadedDraws = 0;
    stats_.uploadedBytes = 0;
    refreshAllocationStats();
}

void IndirectBufferUploader::destroy() noexcept {
    if (mapped_ != nullptr) {
        rhi::unmapMemory(device_, allocation_.memory);
        mapped_ = nullptr;
    }
    if (allocation_.buffer.valid()) {
        rhi::destroyBuffer(device_, allocation_);
    }
    allocation_ = {};
    stats_ = {};
}

bool IndirectBufferUploader::ensureAllocation() {
    if (allocation_.buffer.valid() && (mapped_ != nullptr)) {
        return true;
    }
    if (!enabled_ || (totalBytes_ == 0)) {
        return false;
    }

    allocation_ = rhi::createBuffer(device_, rhi::BufferDesc{
                                                 .size = totalBytes_,
                                                 .usage = rhi::BufferUsage::Indirect,
                                             });
    if (!allocation_.buffer.valid()) {
        NXT_LOG_ERROR(Renderer, None, "indirect GPU buffer allocation failed: bytes={}", totalBytes_);
        allocation_ = {};
        return false;
    }

    mapped_ = rhi::mapMemory(device_, allocation_.memory, 0, static_cast<std::size_t>(totalBytes_));
    if (mapped_ == nullptr) {
        NXT_LOG_ERROR(Renderer, None, "indirect GPU buffer map failed: bytes={}", totalBytes_);
        rhi::destroyBuffer(device_, allocation_);
        allocation_ = {};
        return false;
    }

    ++stats_.allocationCount;
    return true;
}

void IndirectBufferUploader::refreshAllocationStats() noexcept {
    const bool allocated = allocation_.buffer.valid();
    stats_.bufferCount = allocated ? 1u : 0u;
    stats_.allocatedBytes = allocated ? totalBytes_ : 0u;
}

} // namespace nxt::renderer
