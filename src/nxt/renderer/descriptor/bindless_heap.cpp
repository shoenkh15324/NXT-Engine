#include <algorithm>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/descriptor/bindless_heap.hpp>

namespace nxt::renderer {

void BindlessHeap::resetPool(Pool& pool, std::uint32_t capacity) {
    pool.capacity = capacity;
    pool.allocated = 0;
    pool.used.assign(capacity, 0);
    pool.freeList.clear();
    pool.freeList.reserve(capacity);

    // 뒤에서 꺼내므로 역순으로 넣는다. 첫 할당이 0이 되고 이후 1, 2, ...로 간다.
    for (std::uint32_t index = capacity; index > 0; --index) {
        pool.freeList.push_back(index - 1u);
    }
}

BindlessHeap::BindlessHeap(const BindlessHeapDesc& desc) : enabled_{desc.enabled} {
    if (!enabled_) {
        return;
    }

    for (std::size_t type = 0; type < kBindlessDescriptorTypeCount; ++type) {
        const std::uint32_t requested = desc.capacities[type];
        const std::uint32_t capacity = (requested < kMaxBindlessDescriptors) ? requested : kMaxBindlessDescriptors;
        resetPool(pools_[type], capacity);
    }
}

BindlessAllocation BindlessHeap::allocate(BindlessDescriptorType type) {
    if (!enabled_) {
        return {.error = BindlessHeapError::Unsupported, .index = kInvalidBindlessIndex};
    }

    const std::size_t typeIndex = bindlessTypeIndex(type);
    if (typeIndex >= kBindlessDescriptorTypeCount) {
        return {.error = BindlessHeapError::InvalidIndex, .index = kInvalidBindlessIndex};
    }

    Pool& pool = pools_[typeIndex];
    if (pool.freeList.empty()) {
        return {.error = BindlessHeapError::HeapFull, .index = kInvalidBindlessIndex};
    }

    const std::uint32_t index = pool.freeList.back();
    pool.freeList.pop_back();
    NXT_ASSERT(index < pool.used.size());
    NXT_ASSERT(pool.used[index] == 0);

    pool.used[index] = 1;
    ++pool.allocated;
    ++allocationCount_;

    std::uint32_t total = 0;
    for (const Pool& entry : pools_) {
        total += entry.allocated;
    }
    if (total > peakAllocated_) {
        peakAllocated_ = total;
    }

    return {.error = BindlessHeapError::None, .index = index};
}

BindlessHeapError BindlessHeap::free(BindlessDescriptorType type, std::uint32_t index) noexcept {
    if (!enabled_) {
        return BindlessHeapError::Unsupported;
    }

    const std::size_t typeIndex = bindlessTypeIndex(type);
    if (typeIndex >= kBindlessDescriptorTypeCount) {
        return BindlessHeapError::InvalidIndex;
    }

    Pool& pool = pools_[typeIndex];
    if (index >= pool.capacity) {
        return BindlessHeapError::InvalidIndex;
    }
    if (pool.used[index] == 0) {
        return BindlessHeapError::AlreadyFreed;
    }

    pool.used[index] = 0;
    NXT_ASSERT(pool.allocated > 0);
    --pool.allocated;
    pool.freeList.push_back(index);
    return BindlessHeapError::None;
}

bool BindlessHeap::contains(BindlessDescriptorType type, std::uint32_t index) const noexcept {
    if (!enabled_) {
        return false;
    }

    const std::size_t typeIndex = bindlessTypeIndex(type);
    if (typeIndex >= kBindlessDescriptorTypeCount) {
        return false;
    }

    const Pool& pool = pools_[typeIndex];
    return (index < pool.capacity) && (pool.used[index] != 0);
}

void BindlessHeap::clear() noexcept {
    for (Pool& pool : pools_) {
        pool.allocated = 0;
        std::fill(pool.used.begin(), pool.used.end(), std::uint8_t{0});
        pool.freeList.clear();
        for (std::uint32_t index = pool.capacity; index > 0; --index) {
            pool.freeList.push_back(index - 1u);
        }
    }
    peakAllocated_ = 0;
    allocationCount_ = 0;
    reallocationCount_ = 0;
}

std::uint32_t BindlessHeap::capacity(BindlessDescriptorType type) const noexcept {
    const std::size_t typeIndex = bindlessTypeIndex(type);
    return (typeIndex < kBindlessDescriptorTypeCount) ? pools_[typeIndex].capacity : 0;
}

std::uint32_t BindlessHeap::allocated(BindlessDescriptorType type) const noexcept {
    const std::size_t typeIndex = bindlessTypeIndex(type);
    return (typeIndex < kBindlessDescriptorTypeCount) ? pools_[typeIndex].allocated : 0;
}

BindlessHeapStats BindlessHeap::stats() const noexcept {
    BindlessHeapStats result{};
    result.enabled = enabled_;

    for (std::size_t type = 0; type < kBindlessDescriptorTypeCount; ++type) {
        result.types[type].capacity = pools_[type].capacity;
        result.types[type].allocated = pools_[type].allocated;
        result.totalCapacity += pools_[type].capacity;
        result.totalAllocated += pools_[type].allocated;
        result.memoryBytes +=
            static_cast<std::uint64_t>(pools_[type].used.capacity() * sizeof(std::uint8_t)) +
            static_cast<std::uint64_t>(pools_[type].freeList.capacity() * sizeof(std::uint32_t));
    }

    result.peakAllocated = peakAllocated_;
    result.allocationCount = allocationCount_;
    result.reallocationCount = reallocationCount_;
    return result;
}

BindlessHeapDesc makeBindlessHeapDesc(const ::nxt::graphics::rhi::DeviceFeatures& features) noexcept {
    BindlessHeapDesc desc{};
    desc.enabled = features.descriptorIndexing;
    if (!desc.enabled) {
        return desc;
    }

    const auto clamp = [](std::uint32_t limit) noexcept -> std::uint32_t {
        if (limit == 0) {
            return kMaxBindlessDescriptors;
        }
        return (limit < kMaxBindlessDescriptors) ? limit : kMaxBindlessDescriptors;
    };

    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::SampledImage)] =
        clamp(features.maxPerStageDescriptorSampledImages);
    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::Sampler)] = clamp(features.maxPerStageDescriptorSamplers);
    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::UniformBuffer)] =
        clamp(features.maxPerStageDescriptorUniformBuffers);
    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::StorageBuffer)] =
        clamp(features.maxPerStageDescriptorStorageBuffers);
    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::StorageImage)] =
        clamp(features.maxPerStageDescriptorStorageImages);

    return desc;
}

BindlessHeapDesc makeBindlessArrayHeapDesc() noexcept {
    BindlessHeapDesc desc{};
    desc.enabled = true;
    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::SampledImage)] = kBindlessTextureCapacity;
    desc.capacities[bindlessTypeIndex(BindlessDescriptorType::UniformBuffer)] = kBindlessMaterialCapacity;
    return desc;
}

} // namespace nxt::renderer
