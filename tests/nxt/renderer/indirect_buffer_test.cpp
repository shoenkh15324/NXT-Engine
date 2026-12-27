#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <nxt/renderer/indirect/indirect_buffer.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <span>

namespace {

using nxt::renderer::IndirectBuffer;
using nxt::renderer::IndirectBufferDesc;
using nxt::renderer::IndirectBufferError;
using nxt::renderer::indirectBufferSlot;
using nxt::renderer::IndirectBufferUploader;
using nxt::renderer::IndirectBufferView;
using nxt::renderer::IndirectDrawCommand;
using nxt::renderer::indirectDrawCommandSize;
using nxt::renderer::IndirectDrawMode;
using nxt::renderer::IndirectGpuUploadStats;
using nxt::renderer::IndirectGpuView;
using nxt::renderer::IndirectIndexedDrawCommand;
using nxt::renderer::kFrameUniformSlots;
using nxt::renderer::kIndirectBufferFrameSlots;
using nxt::renderer::kIndirectDrawCommandSize;
using nxt::renderer::kIndirectIndexedDrawCommandSize;
using nxt::renderer::kInvalidIndirectSlot;
using nxt::renderer::makeIndirectBufferDesc;

class StubDevice final : public nxt::graphics::rhi::Device {
public:
    [[nodiscard]]
    nxt::graphics::rhi::Queue graphicsQueue() const noexcept override {
        return {};
    }

    [[nodiscard]]
    nxt::graphics::rhi::Queue presentQueue() const noexcept override {
        return {};
    }

    [[nodiscard]]
    const nxt::graphics::rhi::DeviceFeatures& features() const noexcept override {
        return deviceFeatures;
    }

    void waitIdle() const override {}

    nxt::graphics::rhi::DeviceFeatures deviceFeatures{};
};

[[nodiscard]]
IndirectBufferDesc bufferDesc(IndirectDrawMode mode, std::uint32_t frameSlots, std::uint32_t maxDraws) {
    IndirectBufferDesc desc{};
    desc.enabled = true;
    desc.frameSlots = frameSlots;
    desc.maxDrawsPerFrame = maxDraws;
    desc.mode = mode;
    return desc;
}

} // namespace

TEST_CASE("IndirectBuffer command layouts match Vulkan indirect argument sizes (5-B1)") {
    CHECK(sizeof(IndirectDrawCommand) == kIndirectDrawCommandSize);
    CHECK(sizeof(IndirectIndexedDrawCommand) == kIndirectIndexedDrawCommandSize);
    CHECK(kIndirectDrawCommandSize == 16u);
    CHECK(kIndirectIndexedDrawCommandSize == 20u);
    CHECK(indirectDrawCommandSize(IndirectDrawMode::NonIndexed) == 16u);
    CHECK(indirectDrawCommandSize(IndirectDrawMode::Indexed) == 20u);

    CHECK(kIndirectBufferFrameSlots == static_cast<std::uint32_t>(kFrameUniformSlots));
    CHECK(kIndirectBufferFrameSlots >= 3u);
    CHECK(nxt::renderer::kIndirectCullSourceSize == 160u);
    CHECK(nxt::renderer::kIndirectObjectRecordSize == 128u);
    CHECK(nxt::renderer::kIndirectMultiCountHeader == 4u);
    CHECK(nxt::renderer::kIndirectMultiSegmentChunk > 0u);
    CHECK(nxt::renderer::kIndirectCullWorkgroupSize == 64u);
    CHECK(nxt::renderer::kIndirectMultiSegmentChunk % nxt::renderer::kIndirectCullWorkgroupSize == 0u);
    const nxt::renderer::IndirectMultiDrawSegment segment{};
    CHECK(segment.firstSource == 0u);
    CHECK(segment.sourceCount == 0u);
    CHECK(segment.drawKind == 0u);
    CHECK_FALSE(segment.mesh.valid());
    CHECK_FALSE(segment.texture.valid());
    CHECK(indirectBufferSlot(0, 16) == 0u);
    CHECK(indirectBufferSlot(15, 16) == 15u);
    CHECK(indirectBufferSlot(16, 16) == 0u);
    CHECK(indirectBufferSlot(5, 0) == kInvalidIndirectSlot);

    const IndirectDrawCommand command{};
    CHECK(command.vertexCount == 0u);
    CHECK(command.instanceCount == 1u);
    CHECK(command.firstVertex == 0u);
    CHECK(command.firstInstance == 0u);

    const IndirectBufferView view{};
    CHECK_FALSE(view.valid());
    CHECK(view.frameSlot == kInvalidIndirectSlot);
    CHECK(view.stride == 0u);
    CHECK(view.count == 0u);
    CHECK(view.bytes.empty());

    const IndirectGpuView gpuView{};
    CHECK_FALSE(gpuView.valid());
    CHECK_FALSE(gpuView.buffer.valid());
    CHECK(gpuView.byteOffset == 0u);
    CHECK(gpuView.stride == 0u);
    CHECK(gpuView.count == 0u);
    CHECK(gpuView.mode == IndirectDrawMode::NonIndexed);

    const IndirectGpuUploadStats uploadStats{};
    CHECK(uploadStats.frameSlot == kInvalidIndirectSlot);
    CHECK(uploadStats.uploadedDraws == 0u);
    CHECK(uploadStats.uploadedBytes == 0u);
    CHECK(uploadStats.bufferCount == 0u);
    CHECK(uploadStats.allocatedBytes == 0u);
    CHECK(uploadStats.allocationCount == 0u);
}

TEST_CASE("IndirectBuffer disabled rejects recording with Unsupported (5-B1)") {
    IndirectBuffer buffer;
    CHECK_FALSE(buffer.enabled());

    const std::array<IndirectDrawCommand, 1> plain = {IndirectDrawCommand{.vertexCount = 3}};
    const std::array<IndirectIndexedDrawCommand, 1> indexed = {IndirectIndexedDrawCommand{.indexCount = 3}};

    CHECK(buffer.record(0, std::span<const IndirectDrawCommand>(plain)) == IndirectBufferError::Unsupported);
    CHECK(buffer.recordIndexed(0, std::span<const IndirectIndexedDrawCommand>(indexed)) ==
          IndirectBufferError::Unsupported);
    CHECK_FALSE(buffer.viewFor(0).valid());

    const auto stats = buffer.stats();
    CHECK_FALSE(stats.enabled);
    CHECK(stats.frameSlots == 0u);
    CHECK(stats.maxDrawsPerFrame == 0u);
    CHECK(stats.stride == 0u);
    CHECK(stats.slotBytes == 0u);
    CHECK(stats.allocatedSlots == 0u);
    CHECK(stats.memoryBytes == 0u);

    IndirectBuffer invalidSlots(bufferDesc(IndirectDrawMode::NonIndexed, 0, 4));
    CHECK_FALSE(invalidSlots.enabled());
    IndirectBuffer invalidDraws(bufferDesc(IndirectDrawMode::NonIndexed, 2, 0));
    CHECK_FALSE(invalidDraws.enabled());
}

TEST_CASE("IndirectBuffer records deterministic non-indexed arguments (5-B1)") {
    const auto desc = bufferDesc(IndirectDrawMode::NonIndexed, 3, 4);
    IndirectBuffer first(desc);
    IndirectBuffer second(desc);

    const std::array<IndirectDrawCommand, 2> commands = {
        IndirectDrawCommand{.vertexCount = 3, .instanceCount = 2, .firstVertex = 5, .firstInstance = 1},
        IndirectDrawCommand{.vertexCount = 6, .instanceCount = 1, .firstVertex = 0, .firstInstance = 3},
    };

    REQUIRE(first.record(1, std::span<const IndirectDrawCommand>(commands)) == IndirectBufferError::None);
    REQUIRE(second.record(1, std::span<const IndirectDrawCommand>(commands)) == IndirectBufferError::None);

    const IndirectBufferView viewFirst = first.viewFor(1);
    const IndirectBufferView viewSecond = second.viewFor(1);
    CHECK(viewFirst.valid());
    CHECK(viewFirst.frameSlot == 1u);
    CHECK(viewFirst.byteOffset == 1u * 4u * 16u);
    CHECK(viewFirst.stride == 16u);
    CHECK(viewFirst.count == 2u);
    CHECK(viewFirst.mode == IndirectDrawMode::NonIndexed);
    CHECK(viewFirst.bytes.size() == 32u);
    CHECK(viewFirst.bytes.size() == viewSecond.bytes.size());
    CHECK(std::memcmp(viewFirst.bytes.data(), viewSecond.bytes.data(), viewFirst.bytes.size()) == 0);
    CHECK(std::memcmp(viewFirst.bytes.data(), commands.data(), viewFirst.bytes.size()) == 0);

    const auto stats = first.stats();
    CHECK(stats.enabled);
    CHECK(stats.frameSlots == 3u);
    CHECK(stats.maxDrawsPerFrame == 4u);
    CHECK(stats.stride == 16u);
    CHECK(stats.slotBytes == 64u);
    CHECK(stats.allocatedSlots == 1u);
    CHECK(stats.memoryBytes == 64u);
    CHECK(stats.allocationCount == 1u);
    CHECK(stats.recordedDraws == 2u);
    CHECK(stats.recordedBytes == 32u);
}

TEST_CASE("IndirectBuffer indexed layout uses 20 byte arguments and rejects the wrong mode (5-B1)") {
    IndirectBuffer buffer(bufferDesc(IndirectDrawMode::Indexed, 2, 3));

    const std::array<IndirectIndexedDrawCommand, 2> commands = {
        IndirectIndexedDrawCommand{
            .indexCount = 6, .instanceCount = 1, .firstIndex = 3, .vertexOffset = 12, .firstInstance = 2},
        IndirectIndexedDrawCommand{
            .indexCount = 9, .instanceCount = 4, .firstIndex = 0, .vertexOffset = 0, .firstInstance = 1},
    };

    REQUIRE(buffer.recordIndexed(1, std::span<const IndirectIndexedDrawCommand>(commands)) ==
            IndirectBufferError::None);
    const IndirectBufferView view = buffer.viewFor(1);
    CHECK(view.valid());
    CHECK(view.frameSlot == 1u);
    CHECK(view.byteOffset == 1u * 3u * 20u);
    CHECK(view.stride == 20u);
    CHECK(view.count == 2u);
    CHECK(view.mode == IndirectDrawMode::Indexed);
    CHECK(view.bytes.size() == 40u);
    CHECK(std::memcmp(view.bytes.data(), commands.data(), view.bytes.size()) == 0);

    const std::array<IndirectDrawCommand, 1> plain = {IndirectDrawCommand{.vertexCount = 3}};
    CHECK(buffer.record(1, std::span<const IndirectDrawCommand>(plain)) == IndirectBufferError::ModeMismatch);

    IndirectBuffer plainBuffer(bufferDesc(IndirectDrawMode::NonIndexed, 2, 3));
    CHECK(plainBuffer.recordIndexed(1, std::span<const IndirectIndexedDrawCommand>(commands)) ==
          IndirectBufferError::ModeMismatch);
}

TEST_CASE("IndirectBuffer rejects over-limit recordings without partial writes (5-B1)") {
    IndirectBuffer buffer(bufferDesc(IndirectDrawMode::NonIndexed, 2, 2));

    const std::array<IndirectDrawCommand, 1> one = {IndirectDrawCommand{.vertexCount = 3}};
    REQUIRE(buffer.record(0, std::span<const IndirectDrawCommand>(one)) == IndirectBufferError::None);
    const IndirectBufferView before = buffer.viewFor(0);

    const std::array<IndirectDrawCommand, 3> tooMany = {
        IndirectDrawCommand{.vertexCount = 1},
        IndirectDrawCommand{.vertexCount = 2},
        IndirectDrawCommand{.vertexCount = 3},
    };
    CHECK(buffer.record(0, std::span<const IndirectDrawCommand>(tooMany)) == IndirectBufferError::CapacityExceeded);

    const IndirectBufferView after = buffer.viewFor(0);
    CHECK(after.valid());
    CHECK(after.count == before.count);
    CHECK(after.bytes.size() == before.bytes.size());
    CHECK(std::memcmp(after.bytes.data(), before.bytes.data(), before.bytes.size()) == 0);
    CHECK(buffer.stats().recordedDraws == 1u);

    const std::array<IndirectDrawCommand, 2> exact = {IndirectDrawCommand{.vertexCount = 1},
                                                      IndirectDrawCommand{.vertexCount = 2}};
    CHECK(buffer.record(0, std::span<const IndirectDrawCommand>(exact)) == IndirectBufferError::None);
    CHECK(buffer.viewFor(0).count == 2u);

    CHECK(buffer.record(0, std::span<const IndirectDrawCommand>{}) == IndirectBufferError::None);
    CHECK_FALSE(buffer.viewFor(0).valid());
    CHECK(buffer.stats().recordedDraws == 0u);
    CHECK(buffer.stats().recordedBytes == 0u);
}

TEST_CASE("IndirectBuffer wraps frame slots, lazily allocates and reuses storage (5-B1)") {
    IndirectBuffer buffer(bufferDesc(IndirectDrawMode::NonIndexed, 2, 2));
    const std::array<IndirectDrawCommand, 1> one = {IndirectDrawCommand{.vertexCount = 3}};

    REQUIRE(buffer.record(0, std::span<const IndirectDrawCommand>(one)) == IndirectBufferError::None);
    REQUIRE(buffer.record(1, std::span<const IndirectDrawCommand>(one)) == IndirectBufferError::None);
    REQUIRE(buffer.record(2, std::span<const IndirectDrawCommand>(one)) == IndirectBufferError::None);

    const IndirectBufferView view0 = buffer.viewFor(0);
    const IndirectBufferView view2 = buffer.viewFor(2);
    CHECK(view0.frameSlot == 0u);
    CHECK(view2.frameSlot == 0u);
    CHECK(view0.valid());
    CHECK(view2.valid());
    CHECK(view2.bytes.size() == view0.bytes.size());

    auto stats = buffer.stats();
    CHECK(stats.allocatedSlots == 2u);
    CHECK(stats.memoryBytes == 2u * 2u * 16u);
    CHECK(stats.allocationCount == 2u);

    REQUIRE(buffer.record(0, std::span<const IndirectDrawCommand>(one)) == IndirectBufferError::None);
    CHECK(buffer.stats().allocationCount == 2u);

    buffer.clearFrame(1);
    CHECK_FALSE(buffer.viewFor(1).valid());
    CHECK(buffer.viewFor(0).valid());
    CHECK(buffer.stats().allocatedSlots == 2u);

    buffer.clear();
    stats = buffer.stats();
    CHECK(stats.allocatedSlots == 0u);
    CHECK(stats.memoryBytes == 0u);
    CHECK(stats.allocationCount == 0u);
    CHECK_FALSE(buffer.viewFor(0).valid());

    REQUIRE(buffer.record(0, std::span<const IndirectDrawCommand>(one)) == IndirectBufferError::None);
    CHECK(buffer.stats().allocationCount == 1u);
}

TEST_CASE("makeIndirectBufferDesc follows drawIndirect support (5-B1)") {
    nxt::graphics::rhi::DeviceFeatures unsupported;
    const auto disabled = makeIndirectBufferDesc(unsupported, IndirectDrawMode::Indexed, 4, 8);
    CHECK_FALSE(disabled.enabled);
    CHECK(disabled.frameSlots == 0u);
    CHECK(disabled.maxDrawsPerFrame == 0u);

    nxt::graphics::rhi::DeviceFeatures features;
    features.drawIndirect = true;
    const auto desc = makeIndirectBufferDesc(features, IndirectDrawMode::Indexed, 4, 8);
    CHECK(desc.enabled);
    CHECK(desc.frameSlots == 4u);
    CHECK(desc.maxDrawsPerFrame == 8u);
    CHECK(desc.mode == IndirectDrawMode::Indexed);
}

TEST_CASE("IndirectBufferUploader rejects upload when indirect draws are unsupported (5-B2)") {
    StubDevice device;
    nxt::graphics::rhi::DeviceFeatures unsupported;
    const IndirectBufferDesc desc = makeIndirectBufferDesc(unsupported, IndirectDrawMode::NonIndexed);
    IndirectBuffer buffer(desc);
    IndirectBufferUploader uploader(device, desc);

    const IndirectGpuView view = uploader.upload(3, buffer);
    CHECK_FALSE(view.valid());
    CHECK_FALSE(view.buffer.valid());

    const IndirectGpuUploadStats stats = uploader.stats();
    CHECK(stats.frameSlot == kInvalidIndirectSlot);
    CHECK(stats.uploadedDraws == 0u);
    CHECK(stats.uploadedBytes == 0u);
    CHECK(stats.bufferCount == 0u);
    CHECK(stats.allocatedBytes == 0u);
    CHECK(stats.allocationCount == 0u);

    uploader.clearFrame(3);
    CHECK(uploader.stats().frameSlot == kInvalidIndirectSlot);
    uploader.destroy();
    CHECK(uploader.stats().bufferCount == 0u);
}
