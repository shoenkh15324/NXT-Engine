#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/indirect/indirect_buffer.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

class FrameContext;
class MeshRegistry;
class World;

/// @brief 5-B3 CPU visible 압축 셰이더의 입력 struct이다.
struct IndirectSource {
    std::uint32_t visible{0};
    std::uint32_t kind{0};
    std::uint32_t count{0};
    std::uint32_t first{0};
    std::uint32_t vertexOffset{0};
};

inline constexpr std::uint32_t kIndirectSourceSize = 20u;
static_assert(sizeof(IndirectSource) == kIndirectSourceSize, "IndirectSource는 20바이트여야 한다.");

/// @brief GPU 컬링 입력 오브젝트 레코드이다 (5-C4).
struct alignas(16) IndirectCullSource {
    math::Mat4 transform{};
    math::Vec4 boundsMin{};
    math::Vec4 boundsMax{};
    math::Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    /// @brief x=metallic, y=roughness, z=worldSpace(1)/clipSpace(0), w=unused.
    math::Vec4 params{};
    /// @brief x=textureIndex, y=materialIndex, z=unused, w=unused.
    std::array<std::uint32_t, 4> indices{};
    std::uint32_t kind{0};
    std::uint32_t count{0};
    std::uint32_t first{0};
    std::uint32_t vertexOffset{0};
};

inline constexpr std::uint32_t kIndirectCullSourceSize = 160u;
static_assert(sizeof(IndirectCullSource) == kIndirectCullSourceSize, "IndirectCullSource는 160바이트여야 한다.");

/// @brief GPU 컬링이 작성하는 draw별 오브젝트 레코드이다 (5-C4).
struct alignas(16) IndirectObjectRecord {
    math::Mat4 transform{};
    math::Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    math::Vec4 params{};
    std::array<std::uint32_t, 4> indices{};
    /// @brief x=kind, y=sourceIndex, z=visibleOrdinal, w=unused.
    std::array<std::uint32_t, 4> meta{};
};

inline constexpr std::uint32_t kIndirectObjectRecordSize = 128u;
static_assert(sizeof(IndirectObjectRecord) == kIndirectObjectRecordSize,
              "IndirectObjectRecord는 128바이트여야 한다.");

/**
 * @brief 프레임 오브젝트 입력으로 GPU 간접 인수·오브젝트 레코드를 작성하는 경로이다 (5-B3, 5-C4).
 *
 * gpuCull=false이면 CPU visible 목록을 compact하고, gpuCull=true이면 전체 월드 오브젝트를
 * compute shader에서 프러스텀 컬링·순서 보존 compaction한다. 기본 측정 경로에서는 compute를
 * 비동기 compute encoder에 기록하고 CPU fence 대기·readback을 하지 않는다. verify=true일
 * 때만 동기 submit·fence 대기와 CPU 바이트 비교를 수행한다.
 *
 * @note 상태는 record()가 const에서 갱신하므로 mutable이다.
 */
class IndirectGpuWriter final {
public:
    IndirectGpuWriter(const rhi::Device& device, bool enabled, bool gpuCull, bool verify,
                      std::span<const std::uint32_t> compactShader, std::span<const std::uint32_t> cullShader);
    ~IndirectGpuWriter();

    IndirectGpuWriter(const IndirectGpuWriter&) = delete;
    IndirectGpuWriter& operator=(const IndirectGpuWriter&) = delete;
    IndirectGpuWriter(IndirectGpuWriter&&) = delete;
    IndirectGpuWriter& operator=(IndirectGpuWriter&&) = delete;

    /// @brief 프레임 입력을 준비하고 검증 모드이면 동기 GPU 실행·비교까지 수행한다.
    void prepare(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                 const IndirectBuffer& cpuPlain, const IndirectBuffer& cpuIndexed) const;

    /// @brief 비동기 compute encoder에 culling/compaction dispatch를 기록한다.
    /// @return 실제 dispatch를 기록했으면 true.
    [[nodiscard]]
    bool recordCompute(rhi::CommandEncoder& encoder) const;

    /// @brief compute 결과를 drawIndirect/drawIndexedIndirect가 읽을 수 있게 하는 배리어를 기록한다.
    void recordBarrier(rhi::CommandEncoder& encoder) const;

    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    [[nodiscard]]
    bool gpuCull() const noexcept {
        return gpuCull_;
    }

    [[nodiscard]]
    bool ready() const noexcept {
        return ready_;
    }

    [[nodiscard]]
    const IndirectGpuView& drawView() const noexcept {
        return drawView_;
    }

    [[nodiscard]]
    const IndirectGpuView& indexedDrawView() const noexcept {
        return indexedDrawView_;
    }

    [[nodiscard]]
    const IndirectGpuView& sourcePlainView() const noexcept {
        return sourcePlainView_;
    }

    [[nodiscard]]
    const IndirectGpuView& sourceIndexedView() const noexcept {
        return sourceIndexedView_;
    }

    [[nodiscard]]
    std::uint64_t mismatchBytes() const noexcept {
        return mismatchBytes_;
    }

    [[nodiscard]]
    std::uint64_t verifiedFrames() const noexcept {
        return verifiedFrames_;
    }

    [[nodiscard]]
    std::uint64_t sourceBytes() const noexcept {
        return sourceBytes_;
    }

    /// @brief pipeline·descriptor·버퍼를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    struct MappedBuffer {
        rhi::BufferAllocation allocation{};
        void* mapped{nullptr};
    };

    struct CullSlot {
        bool allocated{false};
        rhi::DescriptorSet set{};
        MappedBuffer source{};
        MappedBuffer plainArgs{};
        MappedBuffer indexedArgs{};
        MappedBuffer records{};
        MappedBuffer sourcePlain{};
        MappedBuffer sourceIndexed{};
        MappedBuffer counts{};
    };

    void destroyMapped(MappedBuffer& buffer) noexcept;
    void allocateCompactResources();
    void allocateCullResources();
    void ensureCullSlot(std::uint32_t slot) const;
    void destroyCullSlot(CullSlot& slot) noexcept;

    void recordCompact(rhi::CommandEncoder& encoder, std::uint32_t slot, std::uint32_t count) const;
    void recordCull(rhi::CommandEncoder& encoder, std::uint32_t slot) const;
    void runVerifySync(std::uint32_t slot, bool cullPath) const;
    void verifyCompact(const FrameContext& context, const IndirectBufferView& cpuPlainView,
                       const IndirectBufferView& cpuIndexedView, std::uint32_t slot,
                       std::span<const IndirectSource> sources) const;
    void verifyCull(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                    const std::vector<IndirectCullSource>& sources, std::uint32_t slot) const;

    const rhi::Device& device_;
    bool enabled_{false};
    bool gpuCull_{false};
    bool verify_{false};
    bool destroyed_{false};

    // 5-B3 compact 경로
    rhi::Shader compactShader_{};
    rhi::DescriptorSetLayout compactSetLayout_{};
    rhi::DescriptorPool compactPool_{};
    std::array<rhi::DescriptorSet, kIndirectBufferFrameSlots> compactSets_{};
    rhi::ComputePipeline compactPipeline_{};
    MappedBuffer sourceBuffer_{};
    MappedBuffer plainBuffer_{};
    MappedBuffer indexedBuffer_{};

    // 5-C4 GPU cull 경로
    rhi::Shader cullShader_{};
    rhi::DescriptorSetLayout cullSetLayout_{};
    rhi::DescriptorPool cullPool_{};
    rhi::ComputePipeline cullPipeline_{};
    mutable std::array<CullSlot, kIndirectBufferFrameSlots> cullSlots_{};

    // 검증 모드에서만 사용하는 동기 제출 자원
    rhi::CommandBuffer verifyCommandBuffer_{};
    rhi::Fence verifyFence_{};

    mutable IndirectGpuView drawView_{};
    mutable IndirectGpuView indexedDrawView_{};
    mutable IndirectGpuView sourcePlainView_{};
    mutable IndirectGpuView sourceIndexedView_{};
    mutable bool ready_{false};
    mutable bool logged_{false};
    mutable std::uint64_t mismatchBytes_{0};
    mutable std::uint64_t verifiedFrames_{0};
    mutable std::uint64_t sourceBytes_{0};

    // 비동기 compute 기록을 위해 prepare가 남기는 상태
    mutable bool pendingAsync_{false};
    mutable std::uint32_t pendingSlot_{kInvalidIndirectSlot};
    mutable std::uint32_t pendingCount_{0};
    mutable math::Mat4 pendingViewProjection_{};
    mutable bool pendingCullingEnabled_{true};
};

} // namespace nxt::renderer
