#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer_internal.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

using namespace indirect_gpu_writer_internal;

void fillDrawGeometry(std::uint32_t& kind, std::uint32_t& count, std::uint32_t& first,
                      std::uint32_t& vertexOffset, const GpuMeshEntry* entry) noexcept {
    if ((entry != nullptr) && entry->draw.indexed()) {
        kind = 1u;
        count = entry->draw.indexCount;
        first = entry->draw.firstIndex;
        vertexOffset = entry->draw.vertexOffset;
    } else if (entry != nullptr) {
        kind = 0u;
        count = entry->draw.vertexCount;
        first = entry->draw.firstVertex;
        vertexOffset = 0u;
    } else {
        kind = 0u;
        count = 3u;
        first = 0u;
        vertexOffset = 0u;
    }
}

[[nodiscard]]
IndirectCullSource makeCullSource(const SceneProxy& object, const MeshRegistry& meshes) noexcept {
    const GpuMeshEntry* entry = meshes.find(object.mesh);
    IndirectCullSource source{};
    source.transform = object.model;
    source.boundsMin = math::Vec4{object.bounds.min.x, object.bounds.min.y, object.bounds.min.z, 0.0f};
    source.boundsMax = math::Vec4{object.bounds.max.x, object.bounds.max.y, object.bounds.max.z, 0.0f};
    source.baseColor = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f};
    source.params = math::Vec4{object.metallic, object.roughness,
                               (object.space == ObjectSpace::World) ? 1.0f : 0.0f, 0.0f};
    source.indices = {object.texture.valid() ? object.texture.index() : 0u, 0u, 0u, 0u};
    fillDrawGeometry(source.kind, source.count, source.first, source.vertexOffset, entry);
    return source;
}

[[nodiscard]]
IndirectSource makeIndirectSource(const WorldObject& object, const MeshRegistry& meshes) noexcept {
    const GpuMeshEntry* entry = meshes.find(object.mesh);
    IndirectSource source{};
    source.visible = 1u;
    fillDrawGeometry(source.kind, source.count, source.first, source.vertexOffset, entry);
    return source;
}

[[nodiscard]]
MultiSourceCandidate makeMultiCandidate(const SceneProxy& object, const MeshRegistry& meshes,
                                        const TextureRegistry& textures, bool bindless,
                                        std::uint32_t fallbackTextureIndex) noexcept {
    const GpuMeshEntry* entry = meshes.find(object.mesh);
    const GpuTexture* texture = object.texture.valid() ? textures.find(object.texture) : nullptr;
    const bool textured = bindless ? ((texture != nullptr) && (texture->bindlessIndex != kInvalidBindlessIndex))
                                   : ((texture != nullptr) && texture->descriptorSet.valid());
    const MeshHandle effectiveMesh = (entry != nullptr) ? object.mesh : MeshHandle{};
    const TextureHandle effectiveTexture = (!bindless && textured) ? object.texture : TextureHandle{};

    MultiSourceCandidate candidate{};
    candidate.source.transform = object.model;
    candidate.source.boundsMin = math::Vec4{object.bounds.min.x, object.bounds.min.y, object.bounds.min.z, 0.0f};
    candidate.source.boundsMax = math::Vec4{object.bounds.max.x, object.bounds.max.y, object.bounds.max.z, 0.0f};
    candidate.source.baseColor = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f};
    candidate.source.params = math::Vec4{object.metallic, object.roughness,
                                         (object.space == ObjectSpace::World) ? 1.0f : 0.0f,
                                         textured ? 1.0f : 0.0f};
    const std::uint32_t textureIndex =
        bindless ? (textured ? texture->bindlessIndex : fallbackTextureIndex) : 0u;
    candidate.source.indices = {textureIndex, 0u, 0u, 0u};
    fillDrawGeometry(candidate.source.kind, candidate.source.count, candidate.source.first,
                     candidate.source.vertexOffset, entry);
    candidate.key = MultiSegmentKey{
        .pipelineKind = (entry != nullptr) ? 1u : 0u,
        .drawKind = candidate.source.kind,
        .meshIndex = effectiveMesh.index(),
        .meshGeneration = effectiveMesh.generation(),
        .textureIndex = effectiveTexture.index(),
        .textureGeneration = effectiveTexture.generation(),
    };
    candidate.mesh = effectiveMesh;
    candidate.texture = effectiveTexture;
    return candidate;
}

} // namespace

void IndirectGpuWriter::prepare(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                                const TextureRegistry& textures, bool bindless, std::uint32_t fallbackTextureIndex,
                                const IndirectBuffer& cpuPlain, const IndirectBuffer& cpuIndexed) const {
    drawView_ = {};
    indexedDrawView_ = {};
    sourcePlainView_ = {};
    sourceIndexedView_ = {};
    multiPlainView_ = {};
    multiIndexedView_ = {};
    multiCountBuffer_ = {};
    multiRecordSet_ = {};
    multiSegments_.clear();
    ready_ = false;
    mismatchBytes_ = 0;
    sourceBytes_ = 0;
    pendingAsync_ = false;
    pendingSlot_ = kInvalidIndirectSlot;
    pendingSegmentCount_ = 0;
    pendingMaxBlocksPerSegment_ = 0;

    if (!enabled_) {
        return;
    }

    const std::uint32_t slot = indirectBufferSlot(context.frameIndex, kIndirectBufferFrameSlots);
    if (slot == kInvalidIndirectSlot) {
        return;
    }

    if (multiIndirect_) {
        prepareMulti(context, world, meshes, textures, bindless, fallbackTextureIndex, slot);
        return;
    }

    if (gpuCull_) {
        if (!context.gpuCull || world.objects().empty()) {
            return;
        }
        if (world.objects().size() > kMaxSources) {
            NXT_LOG_ERROR(Renderer, Passes, "gpu cull capacity exceeded: objects={} max={}",
                          world.objects().size(), kMaxSources);
            return;
        }

        ensureCullSlot(slot);
        CullSlot& cullSlot = cullSlots_[slot];

        std::vector<IndirectCullSource> sources;
        sources.reserve(world.objects().size());
        for (const SceneProxy& object : world.objects()) {
            sources.push_back(makeCullSource(object, meshes));
        }

        const std::size_t copyBytes = sources.size() * sizeof(IndirectCullSource);
        std::memcpy(cullSlot.source.mapped, sources.data(), copyBytes);
        sourceBytes_ = static_cast<std::uint64_t>(copyBytes);

        sourcePlainView_ = IndirectGpuView{
            .buffer = cullSlot.sourcePlain.allocation.buffer,
            .byteOffset = 0,
            .stride = kPlainStride,
            .count = static_cast<std::uint32_t>(sources.size()),
            .mode = IndirectDrawMode::NonIndexed,
        };
        sourceIndexedView_ = IndirectGpuView{
            .buffer = cullSlot.sourceIndexed.allocation.buffer,
            .byteOffset = 0,
            .stride = kIndexedStride,
            .count = static_cast<std::uint32_t>(sources.size()),
            .mode = IndirectDrawMode::Indexed,
        };

        auto* segmentDescs = static_cast<SegmentGpuDesc*>(cullSlot.segmentDescs.mapped);
        segmentDescs[0] = SegmentGpuDesc{
            .firstSource = 0u,
            .sourceCount = static_cast<std::uint32_t>(sources.size()),
            .drawKind = 0u,
            .blockStart = 0u,
        };

        pendingSlot_ = slot;
        pendingCount_ = static_cast<std::uint32_t>(sources.size());
        pendingSegmentCount_ = 1u;
        pendingMaxBlocksPerSegment_ = (pendingCount_ + kIndirectCullWorkgroupSize - 1u) / kIndirectCullWorkgroupSize;
        pendingViewProjection_ = context.projection * context.view;
        pendingCullingEnabled_ = context.cullingEnabled;

        if (verify_) {
            runVerifySync(slot, true);
            verifyCull(context, world, meshes, sources, slot);
            return;
        }

        ready_ = true;
        pendingAsync_ = true;
        if (!logged_) {
            NXT_LOG_INFO(Renderer, Passes, "indirect gpu cull active: objects={} verify=off", sources.size());
            logged_ = true;
        }
        return;
    }

    if (!context.indirect || context.drawList.empty()) {
        return;
    }
    if (context.drawList.size() > kMaxSources) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect gpu writer capacity exceeded: draws={} max={}",
                      context.drawList.size(), kMaxSources);
        return;
    }

    std::vector<IndirectSource> sources;
    sources.reserve(context.drawList.size());
    for (const WorldObject* object : context.drawList) {
        sources.push_back(makeIndirectSource(*object, meshes));
    }

    const std::uint64_t sourceOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndirectSourceSize;
    const std::uint64_t plainOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kPlainStride;
    const std::uint64_t indexedOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndexedStride;
    std::memcpy(static_cast<std::byte*>(sourceBuffer_.mapped) + sourceOffset, sources.data(),
                sources.size() * sizeof(IndirectSource));
    sourceBytes_ = static_cast<std::uint64_t>(sources.size() * sizeof(IndirectSource));

    const IndirectBufferView cpuPlainView = cpuPlain.viewFor(context.frameIndex);
    const IndirectBufferView cpuIndexedView = cpuIndexed.viewFor(context.frameIndex);

    pendingSlot_ = slot;
    pendingCount_ = static_cast<std::uint32_t>(sources.size());

    if (verify_) {
        runVerifySync(slot, false);
        verifyCompact(context, cpuPlainView, cpuIndexedView, slot, sources);
        return;
    }

    const std::uint32_t expectedPlain = cpuPlainView.valid() ? cpuPlainView.count : 0u;
    const std::uint32_t expectedIndexed = cpuIndexedView.valid() ? cpuIndexedView.count : 0u;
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
    ready_ = true;
    pendingAsync_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes, "indirect gpu writer active: plain={} indexed={} verify=off",
                     expectedPlain, expectedIndexed);
        logged_ = true;
    }
}

void IndirectGpuWriter::prepareMulti(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                                     const TextureRegistry& textures, bool bindless, std::uint32_t fallbackTextureIndex,
                                     std::uint32_t slot) const {
    if (!context.multiIndirect) {
        return;
    }

    std::vector<MultiSourceCandidate> candidates;
    const auto appendObject = [&](const SceneProxy& object) {
        candidates.push_back(makeMultiCandidate(object, meshes, textures, bindless, fallbackTextureIndex));
    };

    if (gpuCull_ && context.gpuCull) {
        for (const SceneProxy& object : world.objects()) {
            appendObject(object);
        }
    } else {
        if (!context.indirect || context.drawList.empty()) {
            return;
        }
        for (const WorldObject* object : context.drawList) {
            appendObject(*object);
        }
    }

    if (candidates.empty()) {
        return;
    }
    if (candidates.size() > kMaxSources) {
        NXT_LOG_ERROR(Renderer, Passes, "multi indirect capacity exceeded: objects={} max={}", candidates.size(),
                      kMaxSources);
        return;
    }

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const MultiSourceCandidate& lhs, const MultiSourceCandidate& rhs) {
                         return lhs.key < rhs.key;
                     });

    std::vector<IndirectCullSource> sources;
    sources.reserve(candidates.size());
    std::vector<IndirectMultiDrawSegment> segments;
    segments.reserve(candidates.size());
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const bool keyChanged = (index == 0) || !(candidates[index].key == candidates[index - 1].key);
        const bool chunkFull = !segments.empty() && (segments.back().sourceCount >= kIndirectMultiSegmentChunk);
        if (keyChanged || chunkFull) {
            segments.push_back(IndirectMultiDrawSegment{
                .firstSource = static_cast<std::uint32_t>(index),
                .sourceCount = 0u,
                .drawKind = candidates[index].key.drawKind,
                .mesh = candidates[index].mesh,
                .texture = candidates[index].texture,
            });
        }
        const std::uint32_t segmentIndex = static_cast<std::uint32_t>(segments.size() - 1u);
        candidates[index].source.indices[1] = segmentIndex;
        ++segments.back().sourceCount;
        sources.push_back(candidates[index].source);
    }

    ensureCullSlot(slot);
    CullSlot& cullSlot = cullSlots_[slot];
    const std::size_t copyBytes = sources.size() * sizeof(IndirectCullSource);
    std::memcpy(cullSlot.source.mapped, sources.data(), copyBytes);
    sourceBytes_ = static_cast<std::uint64_t>(copyBytes);
    auto* segmentDescs = static_cast<SegmentGpuDesc*>(cullSlot.segmentDescs.mapped);
    std::uint32_t nextBlockStart = 0u;
    std::uint32_t maxBlocksPerSegment = 0u;
    for (std::size_t index = 0; index < segments.size(); ++index) {
        const std::uint32_t blocks =
            (segments[index].sourceCount + kIndirectCullWorkgroupSize - 1u) / kIndirectCullWorkgroupSize;
        segmentDescs[index] = SegmentGpuDesc{
            .firstSource = segments[index].firstSource,
            .sourceCount = segments[index].sourceCount,
            .drawKind = segments[index].drawKind,
            .blockStart = nextBlockStart,
        };
        nextBlockStart += blocks;
        maxBlocksPerSegment = std::max(maxBlocksPerSegment, blocks);
    }
    auto* counts = static_cast<std::uint32_t*>(cullSlot.counts.mapped);
    counts[0] = 0u;
    counts[1] = 0u;
    counts[2] = 0u;
    counts[3] = 0u;

    const std::uint32_t totalSources = static_cast<std::uint32_t>(sources.size());
    multiPlainView_ = IndirectGpuView{
        .buffer = cullSlot.sourcePlain.allocation.buffer,
        .byteOffset = 0,
        .stride = kPlainStride,
        .count = totalSources,
        .mode = IndirectDrawMode::NonIndexed,
    };
    multiIndexedView_ = IndirectGpuView{
        .buffer = cullSlot.sourceIndexed.allocation.buffer,
        .byteOffset = 0,
        .stride = kIndexedStride,
        .count = totalSources,
        .mode = IndirectDrawMode::Indexed,
    };
    multiCountBuffer_ = cullSlot.counts.allocation.buffer;
    multiRecordSet_ = cullSlot.recordSet;
    multiSegments_ = std::move(segments);

    pendingSlot_ = slot;
    pendingCount_ = totalSources;
    pendingSegmentCount_ = static_cast<std::uint32_t>(multiSegments_.size());
    pendingMaxBlocksPerSegment_ = maxBlocksPerSegment;
    pendingViewProjection_ = context.projection * context.view;
    pendingCullingEnabled_ = gpuCull_ && context.gpuCull ? context.cullingEnabled : false;

    if (verify_) {
        runVerifySync(slot, true);
        verifyMulti(context, sources, multiSegments(), slot, pendingCullingEnabled_);
        return;
    }

    ready_ = true;
    pendingAsync_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes, "indirect multi active: objects={} segments={} verify=off", sources.size(),
                     multiSegments_.size());
        logged_ = true;
    }
}


} // namespace nxt::renderer
