#include <doctest/doctest.h>
#include <nxt/renderer/upload/upload_queue.hpp>
#include <string_view>

namespace {

using nxt::graphics::rhi::DeviceFeatures;
using nxt::graphics::rhi::kInvalidQueueFamily;
using nxt::graphics::rhi::QueueRole;
using nxt::renderer::kUploadQueueSlots;
using nxt::renderer::makeUploadQueueDesc;
using nxt::renderer::selectUploadQueueRole;
using nxt::renderer::UploadFrameStats;
using nxt::renderer::UploadQueueDesc;
using nxt::renderer::uploadQueueRoleName;
using nxt::renderer::uploadQueueSlot;
using nxt::renderer::UploadQueueStats;

[[nodiscard]]
DeviceFeatures features(bool compute, bool transfer) {
    DeviceFeatures result{};
    result.dedicatedComputeQueueFamily = compute ? 1u : kInvalidQueueFamily;
    result.dedicatedTransferQueueFamily = transfer ? 2u : kInvalidQueueFamily;
    return result;
}

} // namespace

TEST_CASE("업로드 큐 역할은 transfer → compute → graphics 순으로 고른다 (5-C2)") {
    const DeviceFeatures none = features(false, false);
    CHECK(selectUploadQueueRole(none, false, false) == QueueRole::Graphics);
    CHECK(selectUploadQueueRole(none, true, true) == QueueRole::Graphics);

    const DeviceFeatures computeOnly = features(true, false);
    CHECK(selectUploadQueueRole(computeOnly, false, false) == QueueRole::Graphics);
    CHECK(selectUploadQueueRole(computeOnly, true, false) == QueueRole::Graphics);
    CHECK(selectUploadQueueRole(computeOnly, false, true) == QueueRole::Compute);
    CHECK(selectUploadQueueRole(computeOnly, true, true) == QueueRole::Compute);

    const DeviceFeatures transferOnly = features(false, true);
    CHECK(selectUploadQueueRole(transferOnly, true, false) == QueueRole::Transfer);
    CHECK(selectUploadQueueRole(transferOnly, true, true) == QueueRole::Transfer);
    CHECK(selectUploadQueueRole(transferOnly, false, true) == QueueRole::Graphics);

    const DeviceFeatures both = features(true, true);
    CHECK(selectUploadQueueRole(both, false, true) == QueueRole::Compute);
    CHECK(selectUploadQueueRole(both, true, false) == QueueRole::Transfer);
    CHECK(selectUploadQueueRole(both, true, true) == QueueRole::Transfer);
}

TEST_CASE("업로드 큐 구성과 슬롯 번호 계약을 지킨다 (5-C2)") {
    const UploadQueueDesc desc = makeUploadQueueDesc(features(false, true), true, false);
    CHECK(desc.role == QueueRole::Transfer);
    CHECK(desc.slots == static_cast<std::uint32_t>(kUploadQueueSlots));
    CHECK(kUploadQueueSlots >= 3);

    CHECK(uploadQueueSlot(0, 4) == 0u);
    CHECK(uploadQueueSlot(3, 4) == 3u);
    CHECK(uploadQueueSlot(4, 4) == 0u);
    CHECK(uploadQueueSlot(7, 4) == 3u);
    CHECK(uploadQueueSlot(7, 0) == 0u);

    CHECK(std::string_view{uploadQueueRoleName(QueueRole::Graphics)} == "graphics");
    CHECK(std::string_view{uploadQueueRoleName(QueueRole::Compute)} == "compute");
    CHECK(std::string_view{uploadQueueRoleName(QueueRole::Transfer)} == "transfer");

    const UploadFrameStats frame{};
    CHECK_FALSE(frame.active);
    CHECK_FALSE(frame.submitted);
    CHECK(frame.cpuNs == 0u);
    CHECK(frame.gpuNs == 0u);
    CHECK(frame.waitNs == 0u);
    CHECK(frame.bytes == 0u);
    CHECK(frame.uploads == 0u);
    CHECK_FALSE(frame.gpuTimed);

    const UploadQueueStats stats{};
    CHECK_FALSE(stats.active);
    CHECK(stats.submittedBatches == 0u);
    CHECK(stats.totalUploadedBytes == 0u);
    CHECK(stats.pendingStagingBytes == 0u);
}
