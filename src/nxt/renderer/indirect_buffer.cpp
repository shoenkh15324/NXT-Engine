#include <cstring>
#include <nxt/renderer/indirect_buffer.hpp>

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

} // namespace nxt::renderer
