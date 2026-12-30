#include <doctest/doctest.h>
#include <nxt/renderer/compute/compute_queue.hpp>
#include <string_view>

namespace {

using nxt::graphics::rhi::DeviceFeatures;
using nxt::graphics::rhi::kInvalidQueueFamily;
using nxt::graphics::rhi::QueueRole;
using nxt::renderer::computeQueueRoleName;
using nxt::renderer::computeQueueSlot;
using nxt::renderer::ComputeFrameStats;
using nxt::renderer::ComputeQueueDesc;
using nxt::renderer::ComputeQueueStats;
using nxt::renderer::kComputeQueueSlots;
using nxt::renderer::makeComputeQueueDesc;
using nxt::renderer::selectComputeQueueRole;

[[nodiscard]]
DeviceFeatures features(bool compute) {
    DeviceFeatures result{};
    result.dedicatedComputeQueueFamily = compute ? 1u : kInvalidQueueFamily;
    return result;
}

} // namespace

TEST_CASE("compute queue role selects dedicated compute only when requested (5-C3)") {
    CHECK(selectComputeQueueRole(features(false), false) == QueueRole::Graphics);
    CHECK(selectComputeQueueRole(features(false), true) == QueueRole::Graphics);
    CHECK(selectComputeQueueRole(features(true), false) == QueueRole::Graphics);
    CHECK(selectComputeQueueRole(features(true), true) == QueueRole::Compute);
}

TEST_CASE("compute queue desc and slot contract (5-C3)") {
    const ComputeQueueDesc desc = makeComputeQueueDesc(features(true), true);
    CHECK(desc.role == QueueRole::Compute);
    CHECK(desc.slots == static_cast<std::uint32_t>(kComputeQueueSlots));
    CHECK(kComputeQueueSlots >= 3);

    CHECK(computeQueueSlot(0, 4) == 0u);
    CHECK(computeQueueSlot(3, 4) == 3u);
    CHECK(computeQueueSlot(4, 4) == 0u);
    CHECK(computeQueueSlot(7, 0) == 0u);

    CHECK(std::string_view{computeQueueRoleName(QueueRole::Graphics)} == "graphics");
    CHECK(std::string_view{computeQueueRoleName(QueueRole::Compute)} == "compute");
    CHECK(std::string_view{computeQueueRoleName(QueueRole::Transfer)} == "transfer");

    const ComputeFrameStats frame{};
    CHECK_FALSE(frame.active);
    CHECK_FALSE(frame.submitted);
    CHECK(frame.dispatches == 0u);
    CHECK_FALSE(frame.gpuTimed);

    const ComputeQueueStats stats{};
    CHECK_FALSE(stats.active);
    CHECK(stats.submittedBatches == 0u);
    CHECK(stats.totalDispatches == 0u);
}
