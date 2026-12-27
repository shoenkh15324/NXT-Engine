#include <algorithm>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/compute/compute_queue.hpp>
#include <optional>
#include <utility>

namespace nxt::renderer {

namespace {

[[nodiscard]]
std::uint64_t elapsedNs(core::time::Timestamp end, core::time::Timestamp start) noexcept {
    return (end - start).ns();
}

} // namespace

rhi::QueueRole selectComputeQueueRole(const rhi::DeviceFeatures& features, bool asyncCompute) noexcept {
    if (asyncCompute && features.hasDedicatedComputeQueue()) {
        return rhi::QueueRole::Compute;
    }
    return rhi::QueueRole::Graphics;
}

ComputeQueueDesc makeComputeQueueDesc(const rhi::DeviceFeatures& features, bool asyncCompute) noexcept {
    return ComputeQueueDesc{
        .role = selectComputeQueueRole(features, asyncCompute),
        .slots = static_cast<std::uint32_t>(kComputeQueueSlots),
    };
}

const char* computeQueueRoleName(rhi::QueueRole role) noexcept {
    switch (role) {
        case rhi::QueueRole::Graphics:
            return "graphics";
        case rhi::QueueRole::Compute:
            return "compute";
        case rhi::QueueRole::Transfer:
            return "transfer";
    }
    return "unknown";
}

std::uint32_t computeQueueSlot(std::uint64_t batchIndex, std::uint32_t slots) noexcept {
    return (slots == 0) ? 0u : static_cast<std::uint32_t>(batchIndex % slots);
}

AsyncComputeQueue::AsyncComputeQueue(const rhi::Device& device, const ComputeQueueDesc& desc)
    : device_(device), role_(desc.role), slots_(desc.slots) {
    if (slots_ == 0) {
        return;
    }

    active_ = true;
    slotStates_.resize(slots_);
    for (Slot& slot : slotStates_) {
        slot.commandBuffer = rhi::createCommandBuffer(device_, role_);
        slot.fence = rhi::createFence(device_);
        slot.timestamps = rhi::createTimestampQueryPool(device_, 2, role_);
        slot.inFlight = false;
        slot.open = false;
    }

    stats_.active = true;
    stats_.role = role_;
    stats_.slots = slots_;
    NXT_LOG_INFO(Renderer, Passes, "compute queue created: role={} slots={} timestamps={}",
                 computeQueueRoleName(role_), slots_, slotStates_.front().timestamps.pool.valid());
}

AsyncComputeQueue::~AsyncComputeQueue() {
    destroy();
}

void AsyncComputeQueue::reapCompleted() noexcept {
    for (Slot& slot : slotStates_) {
        if (!slot.inFlight) {
            continue;
        }
        if (!rhi::isSignaled(device_, slot.fence)) {
            continue;
        }
        finishSlot(slot);
    }
}

void AsyncComputeQueue::finishSlot(Slot& slot) noexcept {
    if (slot.timestamps.pool.valid()) {
        const std::optional<std::uint64_t> gpuNs = rhi::readElapsedNs(device_, slot.timestamps, 0, 1);
        if (gpuNs.has_value()) {
            lastGpuNs_ = *gpuNs;
            lastGpuTimed_ = true;
            stats_.lastGpuNs = *gpuNs;
            stats_.lastGpuTimed = true;
        }
    } else {
        lastGpuTimed_ = false;
    }

    slot.batchCpuNs = 0;
    slot.dispatchCount = 0;
    slot.inFlight = false;
    slot.open = false;
    ++stats_.completedBatches;
}

rhi::CommandEncoder* AsyncComputeQueue::beginEncoder() {
    if (!active_ || destroyed_) {
        return nullptr;
    }
    if (encoder_ != nullptr) {
        return encoder_.get();
    }

    reapCompleted();

    const std::uint32_t slotIndex = computeQueueSlot(nextBatchIndex_++, slots_);
    Slot& slot = slotStates_[slotIndex];
    if (slot.inFlight) {
        if (!rhi::isSignaled(device_, slot.fence)) {
            const core::time::Timestamp waitStart = core::time::now();
            rhi::waitFence(device_, slot.fence);
            const std::uint64_t waited = elapsedNs(core::time::now(), waitStart);
            frameWaitNs_ += waited;
            stats_.waitNs += waited;
        }
        finishSlot(slot);
    }

    NXT_ASSERT_MSG(!slot.open, "이미 열린 compute 배치 슬롯을 다시 열려 했다.");
    slot.open = true;
    slot.batchCpuNs = 0;
    slot.dispatchCount = 0;

    rhi::beginCommandBuffer(device_, slot.commandBuffer);
    encoder_ = rhi::CommandEncoder::create(device_, slot.commandBuffer);
    if (slot.timestamps.pool.valid()) {
        encoder_->resetQueryPool(slot.timestamps.pool, 0, 2);
        encoder_->writeTimestamp(slot.timestamps.pool, 0);
    }
    openSlot_ = &slot;
    return encoder_.get();
}

void AsyncComputeQueue::noteDispatch(std::uint32_t count) noexcept {
    if (openSlot_ != nullptr) {
        openSlot_->dispatchCount += count;
    }
}

ComputeFrameStats AsyncComputeQueue::flush(const rhi::Semaphore& signalSemaphore) {
    ComputeFrameStats result{};
    result.active = active_;
    result.role = role_;
    if (!active_ || destroyed_) {
        return result;
    }

    reapCompleted();

    result.waitNs = frameWaitNs_;
    frameWaitNs_ = 0;
    result.gpuNs = lastGpuNs_;
    result.gpuTimed = lastGpuTimed_;
    lastGpuNs_ = 0;
    lastGpuTimed_ = false;

    if (openSlot_ == nullptr) {
        return result;
    }

    Slot& slot = *openSlot_;
    openSlot_ = nullptr;

    if (slot.dispatchCount == 0) {
        encoder_.reset();
        rhi::endCommandBuffer(device_, slot.commandBuffer);
        slot.open = false;
        slot.batchCpuNs = 0;
        slot.dispatchCount = 0;
        return result;
    }

    if (slot.timestamps.pool.valid() && encoder_ != nullptr) {
        encoder_->writeTimestamp(slot.timestamps.pool, 1);
    }
    encoder_.reset();
    rhi::endCommandBuffer(device_, slot.commandBuffer);

    result.dispatches = slot.dispatchCount;

    if (signalSemaphore.valid()) {
        rhi::resetFence(device_, slot.fence);
        const core::time::Timestamp submitStart = core::time::now();
        rhi::submit(device_, slot.commandBuffer, slot.fence, role_, signalSemaphore);
        const std::uint64_t submitNs = elapsedNs(core::time::now(), submitStart);
        result.cpuNs = slot.batchCpuNs + submitNs;
        result.submitted = true;
        slot.inFlight = true;
        slot.open = false;
    } else {
        NXT_LOG_WARN(Renderer, Passes, "compute queue submit without signal semaphore: role={} dispatches={}",
                     computeQueueRoleName(role_), slot.dispatchCount);
        rhi::resetFence(device_, slot.fence);
        rhi::submit(device_, slot.commandBuffer, slot.fence, role_);
        const core::time::Timestamp waitStart = core::time::now();
        rhi::waitFence(device_, slot.fence);
        const std::uint64_t waited = elapsedNs(core::time::now(), waitStart);
        result.cpuNs = slot.batchCpuNs;
        result.waitNs += waited;
        stats_.waitNs += waited;
        result.submitted = false;
        finishSlot(slot);
    }

    stats_.submittedBatches += 1;
    stats_.totalDispatches += result.dispatches;
    return result;
}

ComputeQueueStats AsyncComputeQueue::stats() const noexcept {
    return stats_;
}

void AsyncComputeQueue::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

    if (encoder_ != nullptr) {
        encoder_.reset();
    }
    if (openSlot_ != nullptr) {
        if (openSlot_->open) {
            rhi::endCommandBuffer(device_, openSlot_->commandBuffer);
            openSlot_->open = false;
        }
        openSlot_ = nullptr;
    }

    for (Slot& slot : slotStates_) {
        if (slot.inFlight) {
            if (!rhi::isSignaled(device_, slot.fence)) {
                rhi::waitFence(device_, slot.fence);
            }
            finishSlot(slot);
        }
        if (slot.fence.valid()) {
            rhi::destroyFence(device_, slot.fence);
            slot.fence = {};
        }
        if (slot.commandBuffer.valid()) {
            rhi::destroyCommandBuffer(device_, slot.commandBuffer, role_);
            slot.commandBuffer = {};
        }
        if (slot.timestamps.pool.valid()) {
            rhi::destroyTimestampQueryPool(device_, slot.timestamps);
            slot.timestamps = {};
        }
        slot.batchCpuNs = 0;
        slot.dispatchCount = 0;
    }

    NXT_LOG_INFO(Renderer, Passes, "compute queue cleared: role={} batches={} dispatches={}",
                 computeQueueRoleName(role_), stats_.submittedBatches, stats_.totalDispatches);
}

} // namespace nxt::renderer
