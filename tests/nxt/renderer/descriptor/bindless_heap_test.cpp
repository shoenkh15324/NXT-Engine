#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <nxt/renderer/descriptor/bindless_heap.hpp>
#include <vector>

namespace {

using nxt::renderer::BindlessDescriptorType;
using nxt::renderer::BindlessHeap;
using nxt::renderer::BindlessHeapDesc;
using nxt::renderer::BindlessHeapError;
using nxt::renderer::bindlessTypeIndex;
using nxt::renderer::kInvalidBindlessIndex;
using nxt::renderer::kMaxBindlessDescriptors;

[[nodiscard]]
BindlessHeapDesc heapDesc(std::uint32_t capacity) {
    BindlessHeapDesc desc{};
    desc.enabled = true;
    for (std::uint32_t& value : desc.capacities) {
        value = capacity;
    }
    return desc;
}

} // namespace

TEST_CASE("BindlessHeap disabled heap rejects allocations with Unsupported (5-A1)") {
    BindlessHeap heap;

    CHECK_FALSE(heap.enabled());
    CHECK(heap.stats().enabled == false);
    CHECK(heap.stats().totalCapacity == 0);

    const auto allocation = heap.allocate(BindlessDescriptorType::SampledImage);
    CHECK(allocation.error == BindlessHeapError::Unsupported);
    CHECK(allocation.index == kInvalidBindlessIndex);
    CHECK_FALSE(allocation.ok());

    CHECK(heap.free(BindlessDescriptorType::SampledImage, 0) == BindlessHeapError::Unsupported);
    CHECK_FALSE(heap.contains(BindlessDescriptorType::SampledImage, 0));
}

TEST_CASE("BindlessHeap allocates ascending indices and reports HeapFull at the limit (5-A1)") {
    BindlessHeap heap(heapDesc(3));

    CHECK(heap.enabled());
    CHECK(heap.capacity(BindlessDescriptorType::SampledImage) == 3);

    std::vector<std::uint32_t> indices;
    for (int i = 0; i < 3; ++i) {
        const auto allocation = heap.allocate(BindlessDescriptorType::SampledImage);
        REQUIRE(allocation.ok());
        indices.push_back(allocation.index);
    }
    CHECK(indices == std::vector<std::uint32_t>{0, 1, 2});

    const auto overflow = heap.allocate(BindlessDescriptorType::SampledImage);
    CHECK(overflow.error == BindlessHeapError::HeapFull);
    CHECK(overflow.index == kInvalidBindlessIndex);
    CHECK_FALSE(overflow.ok());
    CHECK(heap.stats().types[bindlessTypeIndex(BindlessDescriptorType::SampledImage)].allocated == 3);
}

TEST_CASE("BindlessHeap same operation order yields the same indices (5-A1)") {
    const auto run = []() {
        BindlessHeap heap(heapDesc(4));
        std::vector<std::uint32_t> indices;

        for (int i = 0; i < 3; ++i) {
            indices.push_back(heap.allocate(BindlessDescriptorType::SampledImage).index);
        }
        CHECK(heap.free(BindlessDescriptorType::SampledImage, 1) == BindlessHeapError::None);
        CHECK(heap.free(BindlessDescriptorType::SampledImage, 0) == BindlessHeapError::None);
        for (int i = 0; i < 3; ++i) {
            indices.push_back(heap.allocate(BindlessDescriptorType::SampledImage).index);
        }
        return indices;
    };

    CHECK(run() == run());
}

TEST_CASE("BindlessHeap reuses freed slots in LIFO order (5-A1)") {
    BindlessHeap heap(heapDesc(4));

    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 0);
    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 1);
    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 2);

    CHECK(heap.free(BindlessDescriptorType::SampledImage, 1) == BindlessHeapError::None);
    CHECK(heap.free(BindlessDescriptorType::SampledImage, 0) == BindlessHeapError::None);

    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 0);
    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 1);
    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 3);
}

TEST_CASE("BindlessHeap keeps descriptor types independent (5-A1)") {
    BindlessHeap heap(heapDesc(2));

    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 0);
    CHECK(heap.allocate(BindlessDescriptorType::UniformBuffer).index == 0);
    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 1);
    CHECK(heap.allocate(BindlessDescriptorType::UniformBuffer).index == 1);

    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).error == BindlessHeapError::HeapFull);
    CHECK(heap.allocate(BindlessDescriptorType::UniformBuffer).error == BindlessHeapError::HeapFull);
}

TEST_CASE("BindlessHeap rejects double free and out-of-range indices (5-A1)") {
    BindlessHeap heap(heapDesc(2));

    REQUIRE(heap.allocate(BindlessDescriptorType::SampledImage).index == 0);
    CHECK(heap.contains(BindlessDescriptorType::SampledImage, 0));

    CHECK(heap.free(BindlessDescriptorType::SampledImage, 0) == BindlessHeapError::None);
    CHECK_FALSE(heap.contains(BindlessDescriptorType::SampledImage, 0));
    CHECK(heap.free(BindlessDescriptorType::SampledImage, 0) == BindlessHeapError::AlreadyFreed);
    CHECK(heap.free(BindlessDescriptorType::SampledImage, 2) == BindlessHeapError::InvalidIndex);
    CHECK(heap.free(BindlessDescriptorType::SampledImage, kInvalidBindlessIndex) == BindlessHeapError::InvalidIndex);
}

TEST_CASE("BindlessHeap clear resets allocations and reuse order (5-A1)") {
    BindlessHeap heap(heapDesc(2));

    REQUIRE(heap.allocate(BindlessDescriptorType::SampledImage).index == 0);
    REQUIRE(heap.allocate(BindlessDescriptorType::UniformBuffer).index == 0);
    REQUIRE(heap.stats().peakAllocated == 2);

    heap.clear();

    CHECK(heap.stats().totalAllocated == 0);
    CHECK(heap.stats().peakAllocated == 0);
    CHECK(heap.allocate(BindlessDescriptorType::SampledImage).index == 0);
    CHECK(heap.allocate(BindlessDescriptorType::UniformBuffer).index == 0);
}

TEST_CASE("BindlessHeap reports allocation, reallocation and memory stats (5-A4)") {
    BindlessHeap disabled;
    CHECK(disabled.stats().allocationCount == 0);
    CHECK(disabled.stats().reallocationCount == 0);
    CHECK(disabled.stats().memoryBytes == 0);

    BindlessHeap heap(heapDesc(4));
    const auto initial = heap.stats();
    CHECK(initial.allocationCount == 0);
    CHECK(initial.reallocationCount == 0);
    CHECK(initial.memoryBytes > 0);

    REQUIRE(heap.allocate(BindlessDescriptorType::SampledImage).ok());
    REQUIRE(heap.allocate(BindlessDescriptorType::UniformBuffer).ok());
    const auto allocated = heap.stats();
    CHECK(allocated.allocationCount == 2);
    CHECK(allocated.reallocationCount == 0);
    CHECK(allocated.memoryBytes == initial.memoryBytes);

    (void)heap.free(BindlessDescriptorType::SampledImage, 0);
    REQUIRE(heap.allocate(BindlessDescriptorType::SampledImage).ok());
    CHECK(heap.stats().allocationCount == 3);
    CHECK(heap.stats().reallocationCount == 0);
}

TEST_CASE("makeBindlessArrayHeapDesc enables fixed texture and material arrays (5-A2)") {
    const auto desc = nxt::renderer::makeBindlessArrayHeapDesc();
    CHECK(desc.enabled);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::SampledImage)] ==
          nxt::renderer::kBindlessTextureCapacity);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::UniformBuffer)] ==
          nxt::renderer::kBindlessMaterialCapacity);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::Sampler)] == 0);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::StorageBuffer)] == 0);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::StorageImage)] == 0);
}

TEST_CASE("makeBindlessHeapDesc follows descriptorIndexing and clamps device limits (5-A1)") {
    nxt::graphics::rhi::DeviceFeatures unsupported;
    const auto disabled = nxt::renderer::makeBindlessHeapDesc(unsupported);
    CHECK_FALSE(disabled.enabled);
    for (const std::uint32_t capacity : disabled.capacities) {
        CHECK(capacity == 0);
    }

    nxt::graphics::rhi::DeviceFeatures features;
    features.descriptorIndexing = true;
    features.maxPerStageDescriptorSampledImages = 128;
    features.maxPerStageDescriptorSamplers = 0;
    features.maxPerStageDescriptorUniformBuffers = kMaxBindlessDescriptors + 10;
    features.maxPerStageDescriptorStorageBuffers = 16;
    features.maxPerStageDescriptorStorageImages = 8;

    const auto desc = nxt::renderer::makeBindlessHeapDesc(features);
    REQUIRE(desc.enabled);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::SampledImage)] == 128);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::Sampler)] == kMaxBindlessDescriptors);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::UniformBuffer)] == kMaxBindlessDescriptors);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::StorageBuffer)] == 16);
    CHECK(desc.capacities[bindlessTypeIndex(BindlessDescriptorType::StorageImage)] == 8);
}
