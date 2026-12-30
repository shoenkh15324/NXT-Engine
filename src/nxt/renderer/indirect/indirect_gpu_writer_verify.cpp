#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer_internal.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace {

using namespace indirect_gpu_writer_internal;

} // namespace

void IndirectGpuWriter::verifyMulti(const FrameContext& context, const std::vector<IndirectCullSource>& sources,
                                    std::span<const IndirectMultiDrawSegment> segments, std::uint32_t slot,
                                    bool cullingEnabled) const {
    const CullSlot& cullSlot = cullSlots_[slot];
    const math::Frustum worldFrustum = math::Frustum::fromViewProjection(context.projection * context.view);
    const math::Frustum clipFrustum = math::Frustum::clipSpace();
    const auto* gpuCounts = static_cast<const std::uint32_t*>(cullSlot.counts.mapped);

    std::uint64_t mismatch = 0;
    std::uint32_t totalPlain = 0;
    std::uint32_t totalIndexed = 0;
    std::uint32_t totalVisible = 0;

    for (std::size_t segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
        const IndirectMultiDrawSegment& segment = segments[segmentIndex];
        std::vector<IndirectDrawCommand> expectedPlain;
        std::vector<std::uint32_t> expectedIndexed;
        std::vector<IndirectObjectRecord> expectedRecords;
        for (std::uint32_t local = 0; local < segment.sourceCount; ++local) {
            const std::uint32_t sourceIndex = segment.firstSource + local;
            const IndirectCullSource& source = sources[sourceIndex];
            if (!sourceVisibleCpu(source, cullingEnabled, worldFrustum, clipFrustum)) {
                continue;
            }
            const std::uint32_t localVisibleOrdinal = static_cast<std::uint32_t>(expectedRecords.size());
            if (source.kind == 0u) {
                expectedPlain.push_back(IndirectDrawCommand{
                    .vertexCount = source.count,
                    .instanceCount = 1u,
                    .firstVertex = source.first,
                    .firstInstance = 0u,
                });
                ++totalPlain;
            } else {
                const std::size_t base = expectedIndexed.size();
                expectedIndexed.resize(base + 5u, 0u);
                expectedIndexed[base + 0u] = source.count;
                expectedIndexed[base + 1u] = 1u;
                expectedIndexed[base + 2u] = source.first;
                expectedIndexed[base + 3u] = source.vertexOffset;
                expectedIndexed[base + 4u] = 0u;
                ++totalIndexed;
            }
            expectedRecords.push_back(makeObjectRecordFromSource(source, sourceIndex, localVisibleOrdinal,
                                                                 static_cast<std::uint32_t>(segmentIndex)));
        }
        const std::uint32_t expectedSegmentCount = static_cast<std::uint32_t>(expectedRecords.size());
        totalVisible += expectedSegmentCount;
        if (gpuCounts[kIndirectMultiCountHeader + segmentIndex] != expectedSegmentCount) {
            ++mismatch;
        }
        if (!expectedPlain.empty()) {
            const std::byte* gpuPlain = static_cast<const std::byte*>(cullSlot.sourcePlain.mapped) +
                                        static_cast<std::size_t>(segment.firstSource) * kPlainStride;
            mismatch += byteMismatch(gpuPlain, expectedPlain.data(),
                                     expectedPlain.size() * sizeof(IndirectDrawCommand));
        }
        if (!expectedIndexed.empty()) {
            const std::byte* gpuIndexed = static_cast<const std::byte*>(cullSlot.sourceIndexed.mapped) +
                                          static_cast<std::size_t>(segment.firstSource) * kIndexedStride;
            mismatch += byteMismatch(gpuIndexed, expectedIndexed.data(),
                                     expectedIndexed.size() * sizeof(std::uint32_t));
        }
        if (!expectedRecords.empty()) {
            const std::byte* gpuRecords = static_cast<const std::byte*>(cullSlot.records.mapped) +
                                          static_cast<std::size_t>(segment.firstSource) * kIndirectObjectRecordSize;
            mismatch += byteMismatch(gpuRecords, expectedRecords.data(),
                                     expectedRecords.size() * sizeof(IndirectObjectRecord));
        }
    }

    if (gpuCounts[0] != totalPlain) {
        ++mismatch;
    }
    if (gpuCounts[1] != totalIndexed) {
        ++mismatch;
    }
    if (gpuCounts[2] != totalVisible) {
        ++mismatch;
    }

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes,
                      "indirect multi verify failed: segments={} visible={} expectedVisible={} mismatchBytes={}",
                      segments.size(), gpuCounts[2], totalVisible, mismatch);
        ready_ = false;
        return;
    }

    ready_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes,
                     "indirect multi active: objects={} segments={} visible={} mismatchBytes=0",
                     sources.size(), segments.size(), totalVisible);
        logged_ = true;
    }
}

void IndirectGpuWriter::runVerifySync(std::uint32_t slot, bool cullPath) const {
    rhi::resetFence(device_, verifyFence_);
    rhi::beginCommandBuffer(device_, verifyCommandBuffer_);
    {
        auto encoder = rhi::CommandEncoder::create(device_, verifyCommandBuffer_);
        if (cullPath) {
            recordCull(*encoder, slot);
        } else {
            recordCompact(*encoder, slot, pendingCount_);
        }
    }
    rhi::endCommandBuffer(device_, verifyCommandBuffer_);
    rhi::submit(device_, verifyCommandBuffer_, verifyFence_);
    rhi::waitFence(device_, verifyFence_);
}

void IndirectGpuWriter::verifyCompact(const FrameContext& context, const IndirectBufferView& cpuPlainView,
                                      const IndirectBufferView& cpuIndexedView, std::uint32_t slot,
                                      std::span<const IndirectSource> sources) const {
    const std::uint64_t plainOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kPlainStride;
    const std::uint64_t indexedOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndexedStride;

    const std::uint32_t expectedPlain = cpuPlainView.valid() ? cpuPlainView.count : 0u;
    const std::uint32_t expectedIndexed = cpuIndexedView.valid() ? cpuIndexedView.count : 0u;
    std::uint32_t gpuPlainCount = 0;
    std::uint32_t gpuIndexedCount = 0;
    for (const IndirectSource& source : sources) {
        if (source.kind == 0u) {
            ++gpuPlainCount;
        } else {
            ++gpuIndexedCount;
        }
    }

    std::uint64_t mismatch = 0;
    if (gpuPlainCount != expectedPlain) {
        mismatch += 1;
    }
    if (gpuIndexedCount != expectedIndexed) {
        mismatch += 1;
    }

    const std::byte* gpuPlain = static_cast<const std::byte*>(plainBuffer_.mapped) + plainOffset;
    const std::byte* gpuIndexed = static_cast<const std::byte*>(indexedBuffer_.mapped) + indexedOffset;
    if ((expectedPlain > 0) && cpuPlainView.valid()) {
        mismatch += byteMismatch(gpuPlain, cpuPlainView.bytes.data(),
                                 static_cast<std::size_t>(expectedPlain) * kPlainStride);
    }
    if ((expectedIndexed > 0) && cpuIndexedView.valid()) {
        mismatch += byteMismatch(gpuIndexed, cpuIndexedView.bytes.data(),
                                 static_cast<std::size_t>(expectedIndexed) * kIndexedStride);
    }

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect gpu verify failed: plain={} indexed={} mismatchBytes={}",
                      gpuPlainCount, gpuIndexedCount, mismatch);
        ready_ = false;
        return;
    }

    ready_ = true;
    if (expectedPlain > 0) {
        drawView_ = IndirectGpuView{
            .buffer = plainBuffer_.allocation.buffer,
            .byteOffset = plainOffset,
            .stride = kPlainStride,
            .count = expectedPlain,
            .mode = IndirectDrawMode::NonIndexed,
        };
    }
    if (expectedIndexed > 0) {
        indexedDrawView_ = IndirectGpuView{
            .buffer = indexedBuffer_.allocation.buffer,
            .byteOffset = indexedOffset,
            .stride = kIndexedStride,
            .count = expectedIndexed,
            .mode = IndirectDrawMode::Indexed,
        };
    }
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes, "indirect gpu writer active: plain={} indexed={} mismatchBytes=0",
                     expectedPlain, expectedIndexed);
        logged_ = true;
    }
    (void)context;
}

void IndirectGpuWriter::verifyCull(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                                   const std::vector<IndirectCullSource>& sources, std::uint32_t slot) const {
    (void)world;
    (void)meshes;
    const CullSlot& cullSlot = cullSlots_[slot];
    const math::Frustum worldFrustum = math::Frustum::fromViewProjection(context.projection * context.view);
    const math::Frustum clipFrustum = math::Frustum::clipSpace();

    std::vector<IndirectDrawCommand> expectedSourcePlain(sources.size());
    for (IndirectDrawCommand& command : expectedSourcePlain) {
        command.instanceCount = 0u;
    }
    std::vector<std::uint32_t> expectedSourceIndexed(sources.size() * 5u, 0u);
    std::vector<IndirectObjectRecord> expectedRecords;
    expectedRecords.reserve(sources.size());
    std::uint32_t expectedPlainCount = 0u;
    std::uint32_t expectedIndexedCount = 0u;

    for (std::size_t i = 0; i < sources.size(); ++i) {
        const IndirectCullSource& source = sources[i];
        const bool visible = sourceVisibleCpu(source, context.cullingEnabled, worldFrustum, clipFrustum);
        if (source.kind == 0u) {
            if (visible) {
                expectedSourcePlain[i] = IndirectDrawCommand{
                    .vertexCount = source.count,
                    .instanceCount = 1u,
                    .firstVertex = source.first,
                    .firstInstance = 0u,
                };
                ++expectedPlainCount;
            }
        } else if (visible) {
            const std::uint32_t base = static_cast<std::uint32_t>(i) * 5u;
            expectedSourceIndexed[base + 0u] = source.count;
            expectedSourceIndexed[base + 1u] = 1u;
            expectedSourceIndexed[base + 2u] = source.first;
            expectedSourceIndexed[base + 3u] = source.vertexOffset;
            expectedSourceIndexed[base + 4u] = 0u;
            ++expectedIndexedCount;
        }

        if (visible) {
            IndirectObjectRecord record{};
            record.transform = source.transform;
            record.baseColor = source.baseColor;
            record.params = source.params;
            record.indices = source.indices;
            record.meta = {source.kind, static_cast<std::uint32_t>(i),
                           static_cast<std::uint32_t>(expectedRecords.size()), 0u};
            expectedRecords.push_back(record);
        }
    }

    const auto* gpuCounts = static_cast<const std::uint32_t*>(cullSlot.counts.mapped);
    std::uint64_t mismatch = 0;
    if (gpuCounts[0] != expectedPlainCount) {
        mismatch += 1;
    }
    if (gpuCounts[1] != expectedIndexedCount) {
        mismatch += 1;
    }
    if (gpuCounts[2] != expectedRecords.size()) {
        mismatch += 1;
    }

    mismatch += byteMismatch(cullSlot.sourcePlain.mapped, expectedSourcePlain.data(),
                             expectedSourcePlain.size() * sizeof(IndirectDrawCommand));
    mismatch += byteMismatch(cullSlot.sourceIndexed.mapped, expectedSourceIndexed.data(),
                             expectedSourceIndexed.size() * sizeof(std::uint32_t));
    mismatch += byteMismatch(cullSlot.records.mapped, expectedRecords.data(),
                             expectedRecords.size() * sizeof(IndirectObjectRecord));

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes,
                      "indirect gpu cull verify failed: plain={} expectedPlain={} indexed={} expectedIndexed={} "
                      "visible={} expectedVisible={} mismatchBytes={}",
                      gpuCounts[0], expectedPlainCount, gpuCounts[1], expectedIndexedCount, gpuCounts[2],
                      expectedRecords.size(), mismatch);
        ready_ = false;
        return;
    }

    ready_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes,
                     "indirect gpu cull active: objects={} plain={} indexed={} visible={} mismatchBytes=0",
                     sources.size(), expectedPlainCount, expectedIndexedCount, expectedRecords.size());
        logged_ = true;
    }
}

} // namespace nxt::renderer
