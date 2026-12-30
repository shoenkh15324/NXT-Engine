#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>

namespace nxt::renderer::indirect_gpu_writer_internal {

inline constexpr std::uint32_t kMaxSources = kMaxIndirectDrawsPerFrame;
inline constexpr std::uint32_t kPlainStride = kIndirectDrawCommandSize;
inline constexpr std::uint32_t kIndexedStride = kIndirectIndexedDrawCommandSize;

struct alignas(16) SegmentGpuDesc {
    std::uint32_t firstSource{0};
    std::uint32_t sourceCount{0};
    std::uint32_t drawKind{0};
    std::uint32_t blockStart{0};
};

static_assert(sizeof(SegmentGpuDesc) == 16u, "SegmentGpuDesc는 16바이트여야 한다.");

[[nodiscard]]
inline std::uint64_t byteMismatch(const void* lhs, const void* rhs, std::size_t bytes) noexcept {
    if (bytes == 0u) {
        return 0u;
    }
    return (std::memcmp(lhs, rhs, bytes) == 0) ? 0u : static_cast<std::uint64_t>(bytes);
}

[[nodiscard]]
inline bool sourceVisibleCpu(const IndirectCullSource& source, bool cullingEnabled,
                             const math::Frustum& worldFrustum, const math::Frustum& clipFrustum) noexcept {
    if (!cullingEnabled) {
        return true;
    }
    const math::Aabb bounds{.min = {source.boundsMin.x, source.boundsMin.y, source.boundsMin.z},
                            .max = {source.boundsMax.x, source.boundsMax.y, source.boundsMax.z}};
    const bool worldSpace = source.params.z > 0.5f;
    return math::intersects(bounds, worldSpace ? worldFrustum : clipFrustum);
}

struct MultiSegmentKey {
    std::uint32_t pipelineKind{0};
    std::uint32_t drawKind{0};
    std::uint32_t meshIndex{0};
    std::uint32_t meshGeneration{0};
    std::uint32_t textureIndex{0};
    std::uint32_t textureGeneration{0};

    [[nodiscard]]
    bool operator<(const MultiSegmentKey& other) const noexcept {
        if (pipelineKind != other.pipelineKind) {
            return pipelineKind < other.pipelineKind;
        }
        if (drawKind != other.drawKind) {
            return drawKind < other.drawKind;
        }
        if (meshIndex != other.meshIndex) {
            return meshIndex < other.meshIndex;
        }
        if (meshGeneration != other.meshGeneration) {
            return meshGeneration < other.meshGeneration;
        }
        if (textureIndex != other.textureIndex) {
            return textureIndex < other.textureIndex;
        }
        return textureGeneration < other.textureGeneration;
    }

    [[nodiscard]]
    bool operator==(const MultiSegmentKey& other) const noexcept {
        return (pipelineKind == other.pipelineKind) && (drawKind == other.drawKind) &&
               (meshIndex == other.meshIndex) && (meshGeneration == other.meshGeneration) &&
               (textureIndex == other.textureIndex) && (textureGeneration == other.textureGeneration);
    }
};

struct MultiSourceCandidate {
    IndirectCullSource source{};
    MultiSegmentKey key{};
    MeshHandle mesh{};
    TextureHandle texture{};
};

[[nodiscard]]
inline IndirectObjectRecord makeObjectRecordFromSource(const IndirectCullSource& source,
                                                       std::uint32_t sourceIndex,
                                                       std::uint32_t visibleOrdinal,
                                                       std::uint32_t segmentIndex) noexcept {
    IndirectObjectRecord record{};
    record.transform = source.transform;
    record.baseColor = source.baseColor;
    record.params = source.params;
    record.indices = {source.indices[0], 0u, 0u, 0u};
    record.meta = {source.kind, sourceIndex, visibleOrdinal, segmentIndex};
    return record;
}

} // namespace nxt::renderer::indirect_gpu_writer_internal
