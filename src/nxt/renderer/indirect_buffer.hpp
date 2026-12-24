#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <span>
#include <type_traits>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 간접 버퍼의 프레임 슬롯 수이다.
///
/// 프레임 레인(FrameContext::frameIndex)마다 슬롯 하나를 쓰고, 슬롯은
/// frameIndex % kIndirectBufferFrameSlots로 정해진다. 다른 프레임 레인 자원과
/// 같은 16슬롯 링을 써서 스왑체인 이미지 수(보통 3)보다 넉넉하고 in-flight
/// 제출과 겹치지 않는다.
inline constexpr std::uint32_t kIndirectBufferFrameSlots = static_cast<std::uint32_t>(kFrameUniformSlots);

/// @brief 한 프레임 슬롯에 기록할 수 있는 최대 draw 인수 수이다.
inline constexpr std::uint32_t kMaxIndirectDrawsPerFrame = 131072u;

/// @brief 유효하지 않은 프레임 슬롯 번호이다.
inline constexpr std::uint32_t kInvalidIndirectSlot = 0xFFFFFFFFu;

/// @brief 비인덱스 간접 draw 인수 하나의 바이트 크기이다 (VkDrawIndirectCommand).
inline constexpr std::uint32_t kIndirectDrawCommandSize = 16u;

/// @brief 인덱스 간접 draw 인수 하나의 바이트 크기이다 (VkDrawIndexedIndirectCommand).
inline constexpr std::uint32_t kIndirectIndexedDrawCommandSize = 20u;

/// @brief 간접 버퍼가 받는 draw 인수 종류이다.
enum class IndirectDrawMode : std::uint8_t {
    /// @brief drawIndirect(VkDrawIndirectCommand) 경로이다.
    NonIndexed = 0,
    /// @brief drawIndexedIndirect(VkDrawIndexedIndirectCommand) 경로이다.
    Indexed,
};

/**
 * @brief 비인덱스 간접 draw 인수 하나이다.
 *
 * VkDrawIndirectCommand와 필드 순서·크기가 같아야 한다. GPU 버퍼에 그대로 복사한다.
 */
struct IndirectDrawCommand {
    std::uint32_t vertexCount{0};
    std::uint32_t instanceCount{1};
    std::uint32_t firstVertex{0};
    std::uint32_t firstInstance{0};
};

/**
 * @brief 인덱스 간접 draw 인수 하나이다.
 *
 * VkDrawIndexedIndirectCommand와 필드 순서·크기가 같아야 한다. vertexOffset은
 * RHI의 DrawIndexedCommand와 맞춰 부호 없는 32비트로 둔다.
 */
struct IndirectIndexedDrawCommand {
    std::uint32_t indexCount{0};
    std::uint32_t instanceCount{1};
    std::uint32_t firstIndex{0};
    std::uint32_t vertexOffset{0};
    std::uint32_t firstInstance{0};
};

static_assert(sizeof(IndirectDrawCommand) == kIndirectDrawCommandSize, "IndirectDrawCommand는 16바이트여야 한다.");
static_assert(sizeof(IndirectIndexedDrawCommand) == kIndirectIndexedDrawCommandSize,
              "IndirectIndexedDrawCommand는 20바이트여야 한다.");
static_assert(std::is_trivially_copyable_v<IndirectDrawCommand>,
              "IndirectDrawCommand는 trivially copyable이어야 한다.");
static_assert(std::is_trivially_copyable_v<IndirectIndexedDrawCommand>,
              "IndirectIndexedDrawCommand는 trivially copyable이어야 한다.");

/// @brief draw 인수 종류에 따른 한 인수의 바이트 크기를 반환한다.
[[nodiscard]]
constexpr std::uint32_t indirectDrawCommandSize(IndirectDrawMode mode) noexcept {
    return (mode == IndirectDrawMode::Indexed) ? kIndirectIndexedDrawCommandSize : kIndirectDrawCommandSize;
}

/**
 * @brief frameIndex에 대응하는 간접 버퍼 슬롯 번호를 반환한다.
 *
 * frameSlots가 0이면 kInvalidIndirectSlot을 돌려준다.
 */
[[nodiscard]]
constexpr std::uint32_t indirectBufferSlot(std::uint32_t frameIndex, std::uint32_t frameSlots) noexcept {
    return (frameSlots == 0) ? kInvalidIndirectSlot : (frameIndex % frameSlots);
}

/// @brief 간접 버퍼 기록 결과 오류이다.
enum class IndirectBufferError : std::uint8_t {
    /// @brief 성공이다.
    None = 0,
    /// @brief drawIndirect를 지원하지 않거나 버퍼가 비활성이다.
    Unsupported,
    /// @brief 한 프레임 슬롯의 최대 draw 수를 넘었다.
    CapacityExceeded,
    /// @brief 버퍼의 draw 인수 종류와 다른 record 함수를 불렀다.
    ModeMismatch,
};

/// @brief 간접 버퍼 생성 설정이다.
struct IndirectBufferDesc {
    /// @brief 버퍼를 켤지 여부이다. DeviceFeatures::drawIndirect에서 온다.
    bool enabled{false};

    /// @brief 프레임 슬롯 수이다. 0이면 비활성으로 만든다.
    std::uint32_t frameSlots{kIndirectBufferFrameSlots};

    /// @brief 한 프레임 슬롯의 최대 draw 인수 수이다. 0이면 비활성으로 만든다.
    std::uint32_t maxDrawsPerFrame{kMaxIndirectDrawsPerFrame};

    /// @brief 버퍼가 받는 draw 인수 종류이다.
    IndirectDrawMode mode{IndirectDrawMode::NonIndexed};
};

/// @brief 한 프레임의 간접 draw 제출에 쓰는 뷰이다.
struct IndirectBufferView {
    /// @brief 이 뷰가 속한 프레임 슬롯 번호이다.
    std::uint32_t frameSlot{kInvalidIndirectSlot};

    /// @brief 논리 버퍼 안에서 이 프레임 슬롯이 시작하는 바이트 오프셋이다.
    std::uint64_t byteOffset{0};

    /// @brief draw 인수 하나의 바이트 크기이다.
    std::uint32_t stride{0};

    /// @brief 기록된 draw 인수 수이다.
    std::uint32_t count{0};

    /// @brief 이 슬롯의 draw 인수 종류이다.
    IndirectDrawMode mode{IndirectDrawMode::NonIndexed};

    /// @brief 기록된 인수 바이트의 CPU 뷰이다.
    std::span<const std::byte> bytes{};

    /// @brief 제출할 draw 인수가 하나 이상 있는지 반환한다.
    [[nodiscard]]
    bool valid() const noexcept {
        return (frameSlot != kInvalidIndirectSlot) && (count > 0) && !bytes.empty();
    }
};

/// @brief 간접 버퍼 통계이다.
struct IndirectBufferStats {
    /// @brief 버퍼가 활성인지 여부이다.
    bool enabled{false};

    /// @brief 설정된 프레임 슬롯 수이다.
    std::uint32_t frameSlots{0};

    /// @brief 한 슬롯의 최대 draw 인수 수이다.
    std::uint32_t maxDrawsPerFrame{0};

    /// @brief draw 인수 하나의 바이트 크기이다.
    std::uint32_t stride{0};

    /// @brief 한 슬롯의 논리 바이트 크기이다 (maxDrawsPerFrame * stride).
    std::uint64_t slotBytes{0};

    /// @brief 지금까지 실제 스토리지를 할당한 슬롯 수이다.
    std::uint32_t allocatedSlots{0};

    /// @brief 현재 살아 있는 슬롯 스토리지의 총 바이트이다.
    std::uint64_t memoryBytes{0};

    /// @brief 슬롯 스토리지를 할당한 누적 횟수이다. 워밍업 뒤에는 늘어나면 안 된다.
    std::uint64_t allocationCount{0};

    /// @brief 마지막으로 성공한 기록의 draw 인수 수이다.
    std::uint32_t recordedDraws{0};

    /// @brief 마지막으로 성공한 기록의 바이트 수이다.
    std::uint64_t recordedBytes{0};
};

/**
 * @brief 간접 draw 인수 배열을 프레임 슬롯별로 관리하는 결정적 계약이다.
 *
 * 각 프레임 슬롯은 고정 크기(maxDrawsPerFrame * stride)의 논리 영역을 가지며,
 * 첫 기록 때 한 번만 스토리지를 할당한다. 같은 frameIndex와 같은 인수열을 넣으면
 * 항상 같은 슬롯, 같은 byteOffset, 같은 바이트 배열이 나온다.
 *
 * 상한을 넘는 기록은 조용히 자르지 않고 CapacityExceeded로 거부하며 슬롯 내용을
 * 바꾸지 않는다. 다른 draw 인수 종류를 기록하면 ModeMismatch로 거부한다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 * @note 실제 GPU 버퍼 생성과 drawIndirect 기록은 5-B2가 연결한다.
 */
class IndirectBuffer final {
public:
    /// @brief 비활성 버퍼를 만든다.
    IndirectBuffer() = default;

    /// @brief 설정에 따라 프레임 슬롯 배열을 준비한다.
    explicit IndirectBuffer(const IndirectBufferDesc& desc);

    IndirectBuffer(const IndirectBuffer&) = delete;
    IndirectBuffer& operator=(const IndirectBuffer&) = delete;
    IndirectBuffer(IndirectBuffer&&) = delete;
    IndirectBuffer& operator=(IndirectBuffer&&) = delete;

    /**
     * @brief 비인덱스 draw 인수 배열을 해당 프레임 슬롯에 기록한다.
     *
     * 같은 슬롯의 이전 제출은 해당 프레임 레인의 fence가 완료된 뒤에만 덮어쓴다고
     * 가정한다. 빈 배열은 슬롯을 비운다.
     */
    [[nodiscard]]
    IndirectBufferError record(std::uint32_t frameIndex, std::span<const IndirectDrawCommand> commands);

    /**
     * @brief 인덱스 draw 인수 배열을 해당 프레임 슬롯에 기록한다.
     */
    [[nodiscard]]
    IndirectBufferError recordIndexed(std::uint32_t frameIndex, std::span<const IndirectIndexedDrawCommand> commands);

    /**
     * @brief 프레임 슬롯의 제출 뷰를 반환한다.
     *
     * 기록된 draw가 없거나 버퍼가 비활성이면 valid()가 false인 뷰를 돌려준다.
     * 반환된 bytes 스팬은 같은 슬롯을 다시 기록하거나 clear할 때까지 유효하다.
     */
    [[nodiscard]]
    IndirectBufferView viewFor(std::uint32_t frameIndex) const noexcept;

    /// @brief 프레임 슬롯의 기록을 비운다. 할당한 스토리지는 유지한다.
    void clearFrame(std::uint32_t frameIndex) noexcept;

    /// @brief 모든 슬롯의 기록과 할당을 해제하고 초기 상태로 되돌린다.
    void clear() noexcept;

    /// @brief 버퍼가 활성인지 반환한다.
    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 이 버퍼가 받는 draw 인수 종류를 반환한다.
    [[nodiscard]]
    IndirectDrawMode mode() const noexcept {
        return mode_;
    }

    /// @brief 현재 용량·할당·마지막 기록 통계를 반환한다.
    [[nodiscard]]
    IndirectBufferStats stats() const noexcept;

private:
    /// @brief 한 프레임 슬롯의 기록 상태이다.
    struct Slot {
        /// @brief 지연 할당된 슬롯 스토리지이다.
        std::vector<std::byte> storage;

        /// @brief 현재 기록된 draw 인수 수이다.
        std::uint32_t count{0};
    };

    /// @brief 공통 기록 경로이다. 종류·상한을 검사한 뒤 바이트를 복사한다.
    [[nodiscard]]
    IndirectBufferError recordRaw(std::uint32_t frameIndex, const void* data, std::size_t count);

    /// @brief 슬롯 스토리지가 없으면 한 번 할당한다.
    void ensureSlot(std::uint32_t slotIndex);

    /// @brief 버퍼 활성 여부이다.
    bool enabled_{false};

    /// @brief 이 버퍼가 받는 draw 인수 종류이다.
    IndirectDrawMode mode_{IndirectDrawMode::NonIndexed};

    /// @brief 프레임 슬롯 수이다.
    std::uint32_t frameSlots_{0};

    /// @brief 한 슬롯의 최대 draw 인수 수이다.
    std::uint32_t maxDrawsPerFrame_{0};

    /// @brief draw 인수 하나의 바이트 크기이다.
    std::uint32_t stride_{0};

    /// @brief 한 슬롯의 논리 바이트 크기이다.
    std::uint64_t slotBytes_{0};

    /// @brief 프레임 슬롯 배열이다.
    std::vector<Slot> slots_{};

    /// @brief 슬롯 스토리지를 할당한 누적 횟수이다.
    std::uint64_t allocationCount_{0};

    /// @brief 마지막으로 성공한 기록의 draw 인수 수이다.
    std::uint32_t recordedDraws_{0};

    /// @brief 마지막으로 성공한 기록의 바이트 수이다.
    std::uint64_t recordedBytes_{0};
};

/// @brief GPU에 올라간 간접 draw 인수 뷰이다.
struct IndirectGpuView {
    /// @brief BufferUsage::Indirect 버퍼이다.
    rhi::Buffer buffer{};

    /// @brief 버퍼 안에서 이 프레임 슬롯이 시작하는 바이트 오프셋이다.
    std::uint64_t byteOffset{0};

    /// @brief draw 인수 하나의 바이트 크기이다.
    std::uint32_t stride{0};

    /// @brief 이번 프레임에 업로드한 draw 인수 수이다.
    std::uint32_t count{0};

    /// @brief 인수 종류이다.
    IndirectDrawMode mode{IndirectDrawMode::NonIndexed};

    [[nodiscard]]
    bool valid() const noexcept {
        return buffer.valid() && (count > 0);
    }
};

/// @brief 간접 버퍼 업로더의 마지막 프레임·할당 통계이다.
struct IndirectGpuUploadStats {
    std::uint32_t frameSlot{kInvalidIndirectSlot};
    std::uint32_t uploadedDraws{0};
    std::uint64_t uploadedBytes{0};
    std::uint32_t bufferCount{0};
    std::uint64_t allocatedBytes{0};
    std::uint64_t allocationCount{0};
};

/**
 * @brief CPU IndirectBuffer 바이트를 GPU 간접 버퍼로 복사한다.
 *
 * 5-B1의 논리 배치(byteOffset = frameSlot * slotBytes)를 그대로 쓰기 위해
 * 모드별 연속 버퍼 하나를 첫 업로드 때 지연 할당하고, 프레임마다 해당 슬롯
 * 구간만 복사한다. 버퍼는 HostVisible | HostCoherent로 매핑한다.
 */
class IndirectBufferUploader final {
public:
    explicit IndirectBufferUploader(const rhi::Device& device, const IndirectBufferDesc& desc) noexcept;
    ~IndirectBufferUploader();

    IndirectBufferUploader(const IndirectBufferUploader&) = delete;
    IndirectBufferUploader& operator=(const IndirectBufferUploader&) = delete;
    IndirectBufferUploader(IndirectBufferUploader&&) = delete;
    IndirectBufferUploader& operator=(IndirectBufferUploader&&) = delete;

    /// @brief 해당 프레임 슬롯의 CPU 바이트를 GPU 버퍼로 복사하고 제출 뷰를 반환한다.
    [[nodiscard]]
    IndirectGpuView upload(std::uint32_t frameIndex, const IndirectBuffer& buffer);

    /// @brief 이번 프레임에 업로드한 것이 없도록 통계만 갱신한다.
    void clearFrame(std::uint32_t frameIndex) noexcept;

    /// @brief GPU 버퍼를 해제한다. device.waitIdle() 뒤에 부른다.
    void destroy() noexcept;

    [[nodiscard]]
    const IndirectGpuUploadStats& stats() const noexcept {
        return stats_;
    }

private:
    [[nodiscard]]
    bool ensureAllocation();

    void refreshAllocationStats() noexcept;

    const rhi::Device& device_;
    IndirectBufferDesc desc_{};
    bool enabled_{false};
    std::uint32_t stride_{0};
    std::uint64_t slotBytes_{0};
    std::uint64_t totalBytes_{0};
    rhi::BufferAllocation allocation_{};
    void* mapped_{nullptr};
    IndirectGpuUploadStats stats_{};
};

/**
 * @brief DeviceFeatures에서 간접 버퍼 설정을 만든다 (5-B1).
 *
 * drawIndirect가 false면 비활성 설정을 돌려준다. 활성이면 요청한 슬롯 수·최대
 * draw 수·종류를 그대로 담는다.
 */
[[nodiscard]]
IndirectBufferDesc makeIndirectBufferDesc(const ::nxt::graphics::rhi::DeviceFeatures& features, IndirectDrawMode mode,
                                          std::uint32_t frameSlots = kIndirectBufferFrameSlots,
                                          std::uint32_t maxDrawsPerFrame = kMaxIndirectDrawsPerFrame) noexcept;

} // namespace nxt::renderer
