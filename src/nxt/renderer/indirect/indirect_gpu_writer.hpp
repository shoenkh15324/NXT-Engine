#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/indirect/indirect_buffer.hpp>
#include <nxt/renderer/mesh/mesh_handle.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

class FrameContext;
class MeshRegistry;
class TextureRegistry;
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

/// @brief GPU 컬링·다중 간접 인수용 오브젝트 입력 레코드이다 (5-C4, 5-C5).
struct alignas(16) IndirectCullSource {
    math::Mat4 transform{};
    math::Vec4 boundsMin{};
    math::Vec4 boundsMax{};
    math::Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    /// @brief x=metallic, y=roughness, z=worldSpace(1)/clipSpace(0), w=useTexture.
    math::Vec4 params{};
    /// @brief x=textureIndex(bindless), y=segmentIndex(5-C5), z/w unused.
    std::array<std::uint32_t, 4> indices{};
    std::uint32_t kind{0};
    std::uint32_t count{0};
    std::uint32_t first{0};
    std::uint32_t vertexOffset{0};
};

inline constexpr std::uint32_t kIndirectCullSourceSize = 160u;
static_assert(sizeof(IndirectCullSource) == kIndirectCullSourceSize, "IndirectCullSource는 160바이트여야 한다.");

/// @brief GPU 컬링이 작성하는 draw별 오브젝트 레코드이다 (5-C4, 5-C5).
struct alignas(16) IndirectObjectRecord {
    math::Mat4 transform{};
    math::Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    /// @brief x=metallic, y=roughness, z=worldSpace(1)/clip(0), w=useTexture.
    math::Vec4 params{};
    /// @brief x=textureIndex(bindless), y/z/w unused.
    std::array<std::uint32_t, 4> indices{};
    /// @brief x=kind, y=sourceIndex, z=visibleOrdinal, w=segmentIndex.
    std::array<std::uint32_t, 4> meta{};
};

inline constexpr std::uint32_t kIndirectObjectRecordSize = 128u;
static_assert(sizeof(IndirectObjectRecord) == kIndirectObjectRecordSize,
              "IndirectObjectRecord는 128바이트여야 한다.");

/// @brief counts 버퍼 앞 네 항목(plain/indexed/visible 예약) 뒤의 세그먼트 count 시작 오프셋이다.
inline constexpr std::uint32_t kIndirectMultiCountHeader = 4u;

/// @brief 다중 간접 한 구간의 최대 소스 수이다. GPU cull dispatch를 병렬화하는 청크 크기이다.
inline constexpr std::uint32_t kIndirectMultiSegmentChunk = 32768u;

/// @brief GPU cull/compaction workgroup 크기이다. 셰이더 local_size_x와 같아야 한다 (5-C5 부채 해소).
inline constexpr std::uint32_t kIndirectCullWorkgroupSize = 64u;
static_assert(kIndirectMultiSegmentChunk % kIndirectCullWorkgroupSize == 0u,
              "다중 간접 청크는 workgroup 크기의 배수여야 한다.");

/**
 * @brief 다중 간접 드로우 한 구간의 렌더 상태이다 (5-C5).
 *
 * 첫Source부터 sourceCount개의 소스가 같은 pipeline·mesh·material set 키로 묶여
 * 인수와 오브젝트 레코드가 이 구간 안에서 순서 보존 compaction된다. draw 인수는
 * firstSource * stride 위치에서 시작하고 count는 counts[4 + segmentIndex]에 있다.
 */
struct IndirectMultiDrawSegment {
    /// @brief 이 구간의 첫 소스 인덱스이며 동시에 draw 인수·레코드 기준 인덱스이다.
    std::uint32_t firstSource{0};

    /// @brief 이 구간에 속한 소스 수이며 drawIndirectCount의 최대 draw 수이다.
    std::uint32_t sourceCount{0};

    /// @brief 0이면 비인덱스 draw, 1이면 인덱스 draw이다.
    std::uint32_t drawKind{0};

    /// @brief 이 구간에 묶인 메시 핸들이다. 무효면 단위 삼각형 경로이다.
    MeshHandle mesh{};

    /// @brief bindless=false일 때 이 구간이 공유하는 텍스처 핸들이다.
    TextureHandle texture{};
};

/**
 * @brief 프레임 오브젝트 입력으로 GPU 간접 인수·오브젝트 레코드를 작성하는 경로이다 (5-B3, 5-C4, 5-C5).
 *
 * gpuCull=false이면 CPU visible 목록을 compact하고, gpuCull=true이면 전체 월드 오브젝트를
 * compute shader에서 프러스텀 컬링·순서 보존 compaction한다. multiIndirect=true이면 소스를
 * (pipeline kind, mesh, material set) 키로 안정 정렬해 연속 구간으로 만들고 구간별로
 * 오브젝트 레코드와 간접 인수를 GPU에 작성한다. 기본 측정 경로에서는 compute를
 * 비동기 compute encoder에 기록하고 CPU fence 대기·readback을 하지 않는다. verify=true일
 * 때만 동기 submit·fence 대기와 CPU 바이트 비교를 수행한다.
 *
 * @note 상태는 record()가 const에서 갱신하므로 mutable이다.
 */
class IndirectGpuWriter final {
public:
    IndirectGpuWriter(const rhi::Device& device, bool enabled, bool gpuCull, bool multiIndirect, bool verify,
                      std::span<const std::uint32_t> compactShader, std::span<const std::uint32_t> cullShader);
    ~IndirectGpuWriter();

    IndirectGpuWriter(const IndirectGpuWriter&) = delete;
    IndirectGpuWriter& operator=(const IndirectGpuWriter&) = delete;
    IndirectGpuWriter(IndirectGpuWriter&&) = delete;
    IndirectGpuWriter& operator=(IndirectGpuWriter&&) = delete;

    /// @brief 프레임 입력을 준비하고 검증 모드이면 동기 GPU 실행·비교까지 수행한다.
    void prepare(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                 const TextureRegistry& textures, bool bindless, std::uint32_t fallbackTextureIndex,
                 const IndirectBuffer& cpuPlain, const IndirectBuffer& cpuIndexed) const;

    /// @brief 비동기 compute encoder에 culling/compaction dispatch를 기록한다.
    /// @return 기록한 compute dispatch 수이며, 기록하지 않았으면 0이다.
    [[nodiscard]]
    std::uint32_t recordCompute(rhi::CommandEncoder& encoder) const;

    /// @brief compute 결과를 drawIndirect/drawIndexedIndirect/drawIndirectCount가 읽을 수 있게 하는 배리어를 기록한다.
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
    bool multiIndirect() const noexcept {
        return multiIndirect_;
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
    const IndirectGpuView& multiPlainView() const noexcept {
        return multiPlainView_;
    }

    [[nodiscard]]
    const IndirectGpuView& multiIndexedView() const noexcept {
        return multiIndexedView_;
    }

    [[nodiscard]]
    const rhi::Buffer& multiCountBuffer() const noexcept {
        return multiCountBuffer_;
    }

    [[nodiscard]]
    const rhi::DescriptorSet& multiRecordSet() const noexcept {
        return multiRecordSet_;
    }

    [[nodiscard]]
    std::span<const IndirectMultiDrawSegment> multiSegments() const noexcept {
        return {multiSegments_.data(), multiSegments_.size()};
    }

    /// @brief GPU 컬링·다중 간접 슬롯이 현재 살아 있는 버퍼 수·바이트·누적 할당 횟수이다.
    [[nodiscard]]
    std::size_t bufferCount() const noexcept {
        return cullBufferCount_;
    }

    [[nodiscard]]
    std::uint64_t bufferBytes() const noexcept {
        return cullBufferBytes_;
    }

    [[nodiscard]]
    std::uint64_t bufferAllocationCount() const noexcept {
        return cullBufferAllocationCount_;
    }

    /// @brief 다중 간접 draw 오브젝트 레코드 storage buffer의 descriptor set layout이다.
    [[nodiscard]]
    const rhi::DescriptorSetLayout& objectRecordLayout() const noexcept {
        return objectRecordLayout_;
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
        std::uint64_t allocatedBytes{0};
        rhi::DescriptorSet set{};
        rhi::DescriptorSet recordSet{};
        MappedBuffer source{};
        MappedBuffer records{};
        MappedBuffer sourcePlain{};
        MappedBuffer sourceIndexed{};
        MappedBuffer counts{};
        MappedBuffer segmentDescs{};
        MappedBuffer blockSums{};
        MappedBuffer blockOffsets{};
        MappedBuffer sourceVisible{};
    };

    void destroyMapped(MappedBuffer& buffer) noexcept;
    void allocateCompactResources();
    void allocateCullResources();
    void ensureCullSlot(std::uint32_t slot) const;
    void destroyCullSlot(CullSlot& slot) noexcept;

    void prepareMulti(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                      const TextureRegistry& textures, bool bindless, std::uint32_t fallbackTextureIndex,
                      std::uint32_t slot) const;

    void recordCompact(rhi::CommandEncoder& encoder, std::uint32_t slot, std::uint32_t count) const;
    void recordCull(rhi::CommandEncoder& encoder, std::uint32_t slot) const;
    void runVerifySync(std::uint32_t slot, bool cullPath) const;
    void verifyCompact(const FrameContext& context, const IndirectBufferView& cpuPlainView,
                       const IndirectBufferView& cpuIndexedView, std::uint32_t slot,
                       std::span<const IndirectSource> sources) const;
    void verifyCull(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                    const std::vector<IndirectCullSource>& sources, std::uint32_t slot) const;
    void verifyMulti(const FrameContext& context, const std::vector<IndirectCullSource>& sources,
                     std::span<const IndirectMultiDrawSegment> segments, std::uint32_t slot,
                     bool cullingEnabled) const;

    const rhi::Device& device_;
    bool enabled_{false};
    bool gpuCull_{false};
    bool multiIndirect_{false};
    bool verify_{false};
    bool destroyed_{false};

    // 다중 간접 draw 오브젝트 레코드 descriptor layout·pool
    rhi::DescriptorSetLayout objectRecordLayout_{};
    rhi::DescriptorPool recordPool_{};

    // 5-B3 compact 경로
    rhi::Shader compactShader_{};
    rhi::DescriptorSetLayout compactSetLayout_{};
    rhi::DescriptorPool compactPool_{};
    std::array<rhi::DescriptorSet, kIndirectBufferFrameSlots> compactSets_{};
    rhi::ComputePipeline compactPipeline_{};
    MappedBuffer sourceBuffer_{};
    MappedBuffer plainBuffer_{};
    MappedBuffer indexedBuffer_{};

    // 5-C4/5-C5 GPU cull·다중 간접 경로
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
    mutable IndirectGpuView multiPlainView_{};
    mutable IndirectGpuView multiIndexedView_{};
    mutable rhi::Buffer multiCountBuffer_{};
    mutable rhi::DescriptorSet multiRecordSet_{};
    mutable std::vector<IndirectMultiDrawSegment> multiSegments_;
    mutable bool ready_{false};
    mutable bool logged_{false};
    mutable std::uint64_t mismatchBytes_{0};
    mutable std::uint64_t verifiedFrames_{0};
    mutable std::uint64_t sourceBytes_{0};
    mutable std::size_t cullBufferCount_{0};
    mutable std::uint64_t cullBufferBytes_{0};
    mutable std::uint64_t cullBufferAllocationCount_{0};

    // 비동기 compute 기록을 위해 prepare가 남기는 상태
    mutable bool pendingAsync_{false};
    mutable std::uint32_t pendingSlot_{kInvalidIndirectSlot};
    mutable std::uint32_t pendingCount_{0};
    mutable std::uint32_t pendingSegmentCount_{0};
    mutable std::uint32_t pendingMaxBlocksPerSegment_{0};
    mutable math::Mat4 pendingViewProjection_{};
    mutable bool pendingCullingEnabled_{true};
};

} // namespace nxt::renderer
