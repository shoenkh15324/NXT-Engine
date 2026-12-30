#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <nxt/renderer/upload/instance_upload.hpp>

namespace {

using nxt::renderer::InstanceData;
using nxt::renderer::instanceUploadSlot;
using nxt::renderer::InstanceUploadStats;
using nxt::renderer::InstanceUploadView;
using nxt::renderer::kFrameUniformSlots;
using nxt::renderer::kInstanceUploadSlots;
using nxt::renderer::kInstanceUploadStride;
using nxt::renderer::planInstanceSlotCapacity;

} // namespace

TEST_CASE("인스턴스 업로드 슬라이스와 stride 계약을 지킨다 (4-D2)") {
    CHECK(sizeof(InstanceData) == 80);
    CHECK(alignof(InstanceData) == 16);
    CHECK(kInstanceUploadStride == 80u);
    CHECK(kInstanceUploadSlots == kFrameUniformSlots);
    CHECK(kInstanceUploadSlots >= 3);

    CHECK(instanceUploadSlot(0) == 0u);
    CHECK(instanceUploadSlot(3) == 3u);
    CHECK(instanceUploadSlot(static_cast<std::uint32_t>(kInstanceUploadSlots)) == 0u);
    CHECK(instanceUploadSlot(static_cast<std::uint32_t>(kInstanceUploadSlots + 5)) == 5u);
}

TEST_CASE("인스턴스 슬롯 capacity는 필요한 만큼만 2의 거듭제곱으로 키운다 (4-D2)") {
    CHECK(planInstanceSlotCapacity(0, 1) == 1u);
    CHECK(planInstanceSlotCapacity(0, 100) == 128u);
    CHECK(planInstanceSlotCapacity(128, 100) == 128u);
    CHECK(planInstanceSlotCapacity(1, 3) == 4u);
    CHECK(planInstanceSlotCapacity(4, 5) == 8u);
    CHECK(planInstanceSlotCapacity(0, 100'000) == 131'072u);
    CHECK(planInstanceSlotCapacity(131'072, 100'000) == 131'072u);
    CHECK(planInstanceSlotCapacity(0, std::numeric_limits<std::uint32_t>::max()) ==
          std::numeric_limits<std::uint32_t>::max());
}

TEST_CASE("인스턴스 업로드 뷰와 통계 기본값은 비어 있다 (4-D2)") {
    const InstanceUploadView view{};
    CHECK_FALSE(view.valid());
    CHECK(view.offset == 0u);
    CHECK(view.stride == 0u);
    CHECK(view.count == 0u);

    const InstanceUploadStats stats{};
    CHECK(stats.uploadedBytes == 0u);
    CHECK(stats.uploadedInstances == 0u);
    CHECK(stats.frameSlot == 0u);
    CHECK(stats.bufferCount == 0u);
    CHECK(stats.allocatedBytes == 0u);
    CHECK(stats.allocationCount == 0u);

    InstanceUploadView nonEmpty{};
    nonEmpty.buffer = nxt::renderer::rhi::Buffer::fromValue(1);
    nonEmpty.stride = kInstanceUploadStride;
    nonEmpty.count = 1;
    CHECK(nonEmpty.valid());
    nonEmpty.count = 0;
    CHECK_FALSE(nonEmpty.valid());
}
