#include <algorithm>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/upload/upload_queue.hpp>
#include <optional>
#include <utility>

namespace nxt::renderer {

namespace {

/// @brief ??Timestamp ?¨Ïù¥ ?úÍ∞Ñ???òÎÖ∏Ï¥àÎ°ú Î∞îÍæº??
[[nodiscard]]
std::uint64_t elapsedNs(core::time::Timestamp end, core::time::Timestamp start) noexcept {
    return (end - start).ns();
}

} // namespace

rhi::QueueRole selectUploadQueueRole(const rhi::DeviceFeatures& features, bool transferQueue,
                                     bool asyncCompute) noexcept {
    if (transferQueue && features.hasDedicatedTransferQueue()) {
        return rhi::QueueRole::Transfer;
    }
    if (asyncCompute && features.hasDedicatedComputeQueue()) {
        return rhi::QueueRole::Compute;
    }
    return rhi::QueueRole::Graphics;
}

UploadQueueDesc makeUploadQueueDesc(const rhi::DeviceFeatures& features, bool transferQueue,
                                    bool asyncCompute) noexcept {
    return UploadQueueDesc{
        .role = selectUploadQueueRole(features, transferQueue, asyncCompute),
        .slots = static_cast<std::uint32_t>(kUploadQueueSlots),
    };
}

const char* uploadQueueRoleName(rhi::QueueRole role) noexcept {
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

std::uint32_t uploadQueueSlot(std::uint64_t batchIndex, std::uint32_t slots) noexcept {
    return (slots == 0) ? 0u : static_cast<std::uint32_t>(batchIndex % slots);
}

AsyncUploadQueue::AsyncUploadQueue(const rhi::Device& device, const UploadQueueDesc& desc)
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
    NXT_LOG_INFO(Renderer, Passes, "upload queue created: role={} slots={} timestamps={}", uploadQueueRoleName(role_),
                 slots_, slotStates_.front().timestamps.pool.valid());
}

AsyncUploadQueue::~AsyncUploadQueue() {
    destroy();
}

void AsyncUploadQueue::reapCompleted() noexcept {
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

void AsyncUploadQueue::finishSlot(Slot& slot) noexcept {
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

    for (rhi::BufferAllocation& staging : slot.staging) {
        if (staging.buffer.valid()) {
            rhi::destroyBuffer(device_, staging);
        }
    }
    if (!slot.staging.empty()) {
        stats_.pendingStagingBuffers -= static_cast<std::uint32_t>(slot.staging.size());
        stats_.pendingStagingBytes -= slot.stagingBytes;
    }
    slot.staging.clear();
    slot.stagingBytes = 0;
    slot.batchCpuNs = 0;
    slot.batchBytes = 0;
    slot.batchUploads = 0;
    slot.inFlight = false;
    slot.open = false;
    ++stats_.completedBatches;
}

rhi::CommandEncoder* AsyncUploadQueue::beginEncoder() {
    if (!active_ || destroyed_) {
        return nullptr;
    }
    if (encoder_ != nullptr) {
        return encoder_.get();
    }

    reapCompleted();

    const std::uint32_t slotIndex = uploadQueueSlot(nextBatchIndex_++, slots_);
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

    NXT_ASSERT_MSG(!slot.open, "?¥Î? ?¥Î¶∞ ?ÖÎ°ú??Î∞∞Ïπò ?¨Î°Ø???§Ïãú ?¥Î†§ ?àÎã§.");
    slot.open = true;
    slot.stagingBytes = 0;
    slot.batchCpuNs = 0;
    slot.batchBytes = 0;
    slot.batchUploads = 0;

    rhi::beginCommandBuffer(device_, slot.commandBuffer);
    encoder_ = rhi::CommandEncoder::create(device_, slot.commandBuffer);
    if (slot.timestamps.pool.valid()) {
        encoder_->resetQueryPool(slot.timestamps.pool, 0, 2);
        encoder_->writeTimestamp(slot.timestamps.pool, 0);
    }
    openSlot_ = &slot;
    return encoder_.get();
}

void AsyncUploadQueue::adoptStaging(rhi::BufferAllocation staging, std::uint64_t bytes) {
    if (openSlot_ == nullptr) {
        if (staging.buffer.valid()) {
            rhi::destroyBuffer(device_, staging);
        }
        return;
    }
    openSlot_->staging.push_back(staging);
    openSlot_->stagingBytes += bytes;
    stats_.pendingStagingBuffers += 1;
    stats_.pendingStagingBytes += bytes;
    stats_.stagingAllocationCount += 1;
    stats_.peakPendingStagingBytes = std::max(stats_.peakPendingStagingBytes, stats_.pendingStagingBytes);
}

void AsyncUploadQueue::addCpuNs(std::uint64_t ns) noexcept {
    if (openSlot_ != nullptr) {
        openSlot_->batchCpuNs += ns;
    }
}

void AsyncUploadQueue::noteUpload(std::uint32_t count, std::uint64_t bytes) noexcept {
    if (openSlot_ != nullptr) {
        openSlot_->batchUploads += count;
        openSlot_->batchBytes += bytes;
    }
}

UploadFrameStats AsyncUploadQueue::flush(const rhi::Semaphore& signalSemaphore) {
    UploadFrameStats result{};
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

    if (slot.batchUploads == 0) {
        // Í∏∞Î°ù???ÖÎ°ú?úÍ? ?ÜÎäî Îπ?Î∞∞Ïπò???úÏ∂ú?òÏ? ?äÎäî??
        encoder_.reset();
        rhi::endCommandBuffer(device_, slot.commandBuffer);
        slot.open = false;
        slot.stagingBytes = 0;
        slot.batchCpuNs = 0;
        slot.batchBytes = 0;
        slot.batchUploads = 0;
        return result;
    }

    if (slot.timestamps.pool.valid() && encoder_ != nullptr) {
        encoder_->writeTimestamp(slot.timestamps.pool, 1);
    }
    encoder_.reset();
    rhi::endCommandBuffer(device_, slot.commandBuffer);

    const std::uint64_t batchedCpuNs = slot.batchCpuNs;
    result.bytes = slot.batchBytes;
    result.uploads = slot.batchUploads;

    if (signalSemaphore.valid()) {
        rhi::resetFence(device_, slot.fence);
        const core::time::Timestamp submitStart = core::time::now();
        rhi::submit(device_, slot.commandBuffer, slot.fence, role_, signalSemaphore);
        const std::uint64_t submitNs = elapsedNs(core::time::now(), submitStart);
        result.cpuNs = batchedCpuNs + submitNs;
        result.submitted = true;
        slot.inFlight = true;
        slot.open = false;
    } else {
        NXT_LOG_WARN(Renderer, Passes, "upload queue submit without signal semaphore: role={} bytes={}",
                     uploadQueueRoleName(role_), slot.batchBytes);
        rhi::resetFence(device_, slot.fence);
        rhi::submit(device_, slot.commandBuffer, slot.fence, role_);
        const core::time::Timestamp waitStart = core::time::now();
        rhi::waitFence(device_, slot.fence);
        const std::uint64_t waited = elapsedNs(core::time::now(), waitStart);
        result.cpuNs = batchedCpuNs;
        result.waitNs += waited;
        stats_.waitNs += waited;
        result.submitted = false;
        finishSlot(slot);
    }

    stats_.submittedBatches += 1;
    stats_.totalUploadedBytes += result.bytes;
    return result;
}

UploadQueueStats AsyncUploadQueue::stats() const noexcept {
    return stats_;
}

void AsyncUploadQueue::destroy() noexcept {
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
        for (rhi::BufferAllocation& staging : slot.staging) {
            if (staging.buffer.valid()) {
                rhi::destroyBuffer(device_, staging);
            }
        }
        if (!slot.staging.empty()) {
            stats_.pendingStagingBuffers -= static_cast<std::uint32_t>(slot.staging.size());
            stats_.pendingStagingBytes -= slot.stagingBytes;
            slot.staging.clear();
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
        slot.stagingBytes = 0;
    }

    stats_.pendingStagingBytes = 0;
    stats_.pendingStagingBuffers = 0;
    NXT_LOG_INFO(Renderer, Passes, "upload queue cleared: role={} batches={} bytes={} stagingAllocations={}",
                 uploadQueueRoleName(role_), stats_.submittedBatches, stats_.totalUploadedBytes,
                 stats_.stagingAllocationCount);
}

} // namespace nxt::renderer
