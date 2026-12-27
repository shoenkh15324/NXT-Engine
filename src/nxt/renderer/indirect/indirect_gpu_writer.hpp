#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/indirect/indirect_buffer.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

class FrameContext;
class MeshRegistry;

/// @brief compute 셰이더 입력 struct이다. shader의 std430 Source와 같은 20바이트이다.
struct IndirectSource {
    /// @brief 이 후보가 visible인지 나타낸다. 0이면 compute가 건너뛴다.
    std::uint32_t visible{0};
    /// @brief draw 종류이다. 0은 비인덱스, 1은 인덱스이다.
    std::uint32_t kind{0};
    /// @brief vertexCount 또는 indexCount이다.
    std::uint32_t count{0};
    /// @brief firstVertex 또는 firstIndex이다.
    std::uint32_t first{0};
    /// @brief 인덱스 draw의 vertexOffset이다. 비인덱스 draw에서는 0이다.
    std::uint32_t vertexOffset{0};
};

/// @brief compute 셰이더 입력 한 건의 바이트 크기이다.
inline constexpr std::uint32_t kIndirectSourceSize = 20u;
static_assert(sizeof(IndirectSource) == kIndirectSourceSize, "IndirectSource는 20바이트여야 한다.");

/**
 * @brief CPU visible 목록을 compute 셰이더로 압축해 간접 draw 인수 버퍼에 쓰는 경로이다.
 *
 * 5-B3는 측정용이므로 compute를 전용 command buffer로 제출하고 fence를 기다린 뒤
 * CPU IndirectBuffer와 바이트 비교한다. 불일치하면 GPU 경로를 켜지 않고 CPU 경로로
 * 폴백한다. 5-C1에서 비동기 compute로 확장한다.
 *
 * @note 상태는 record()가 const인 렌더러에서 갱신하므로 mutable이다.
 */
class IndirectGpuWriter final {
public:
    /**
     * @brief compute pipeline과 프레임 슬롯별 버퍼·descriptor set을 준비한다.
     *
     * @param[in] device        버퍼·파이프라인을 만들 디바이스.
     * @param[in] enabled       간접 경로를 켤지 여부이다. false면 아무 자원도 만들지 않는다.
     * @param[in] computeShader GPU 압축 compute 셰이더 SPIR-V 워드 배열이다. 비면 비활성이다.
     */
    IndirectGpuWriter(const rhi::Device& device, bool enabled, std::span<const std::uint32_t> computeShader);
    ~IndirectGpuWriter();

    IndirectGpuWriter(const IndirectGpuWriter&) = delete;
    IndirectGpuWriter& operator=(const IndirectGpuWriter&) = delete;
    IndirectGpuWriter(IndirectGpuWriter&&) = delete;
    IndirectGpuWriter& operator=(IndirectGpuWriter&&) = delete;

    /**
     * @brief 이번 프레임 입력을 compute로 압축하고 CPU 작성 결과와 비교한다.
     *
     * @param[in] context    프레임 컨텍스트. frameIndex와 drawList를 읽는다.
     * @param[in] meshes     오브젝트의 mesh draw 인수를 찾을 레지스트리.
     * @param[in] cpuPlain   CPU 경로가 작성한 비인덱스 인수 버퍼.
     * @param[in] cpuIndexed CPU 경로가 작성한 인덱스 인수 버퍼.
     */
    void prepare(const FrameContext& context, const MeshRegistry& meshes, const IndirectBuffer& cpuPlain,
                 const IndirectBuffer& cpuIndexed) const;

    /// @brief compute 쓰기 결과를 drawIndirect가 읽을 수 있게 하는 배리어를 기록한다.
    void recordBarrier(rhi::CommandEncoder& encoder) const;

    /// @brief 이번 프레임 GPU 경로를 실제로 기록할 수 있는지 반환한다.
    [[nodiscard]]
    bool ready() const noexcept {
        return ready_;
    }

    /// @brief 이번 프레임 비인덱스 간접 draw 제출 뷰이다.
    [[nodiscard]]
    const IndirectGpuView& drawView() const noexcept {
        return drawView_;
    }

    /// @brief 이번 프레임 인덱스 간접 draw 제출 뷰이다.
    [[nodiscard]]
    const IndirectGpuView& indexedDrawView() const noexcept {
        return indexedDrawView_;
    }

    /// @brief 마지막 검증 프레임에서 CPU·GPU 인수가 달랐던 바이트 수이다.
    [[nodiscard]]
    std::uint64_t mismatchBytes() const noexcept {
        return mismatchBytes_;
    }

    /// @brief GPU 작성 결과를 CPU 결과와 비교한 누적 프레임 수이다.
    [[nodiscard]]
    std::uint64_t verifiedFrames() const noexcept {
        return verifiedFrames_;
    }

    /// @brief 파이프라인·버퍼·descriptor 자원을 해제한다. 여러 번 불러도 안전하다.
    void destroy() noexcept;

private:
    /// @brief CPU가 채우고 GPU가 읽는 프레임 슬롯 매핑 버퍼이다.
    struct MappedBuffer {
        /// @brief buffer와 그 메모리이다.
        rhi::BufferAllocation allocation{};
        /// @brief 할당 전체의 영속 매핑 주소이다.
        void* mapped{nullptr};
    };

    /// @brief 매핑을 풀고 buffer·memory를 해제한다.
    void destroyMapped(MappedBuffer& buffer) noexcept;

    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};

    rhi::Shader shader_{};
    rhi::DescriptorSetLayout setLayout_{};
    rhi::DescriptorPool pool_{};
    std::array<rhi::DescriptorSet, kIndirectBufferFrameSlots> sets_{};
    rhi::ComputePipeline pipeline_{};
    rhi::CommandBuffer commandBuffer_{};
    rhi::Fence fence_{};

    /// @brief compute 입력 Source 배열이다. 프레임 슬롯별로 한 구간씩 쓴다.
    MappedBuffer sourceBuffer_{};
    /// @brief compute가 작성한 비인덱스 draw 인수 배열이다.
    MappedBuffer plainBuffer_{};
    /// @brief compute가 작성한 인덱스 draw 인수 배열이다.
    MappedBuffer indexedBuffer_{};

    mutable IndirectGpuView drawView_{};
    mutable IndirectGpuView indexedDrawView_{};
    mutable bool ready_{false};
    mutable bool logged_{false};
    mutable std::uint64_t mismatchBytes_{0};
    mutable std::uint64_t verifiedFrames_{0};
};

} // namespace nxt::renderer
