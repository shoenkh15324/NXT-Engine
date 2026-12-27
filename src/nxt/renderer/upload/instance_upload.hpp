#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/scene/batch_list.hpp>
#include <span>
#include <type_traits>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief InstanceData 하나의 GPU 바이트 크기이다 (4-D2).
 *
 * 4-D3에서 per-instance vertex stride로 그대로 쓴다. InstanceData는
 * Mat4(64) + Vec4(16) = 80바이트이다.
 */
inline constexpr std::uint32_t kInstanceUploadStride = static_cast<std::uint32_t>(sizeof(InstanceData));

static_assert(sizeof(InstanceData) == 80, "InstanceData는 80바이트여야 한다.");
static_assert(alignof(InstanceData) == 16, "InstanceData는 16바이트 정렬이어야 한다.");
static_assert(std::is_trivially_copyable_v<InstanceData>, "InstanceData는 trivially copyable이어야 한다.");

/**
 * @brief 인스턴스 업로드 슬롯 수이다 (4-D2).
 *
 * 프레임 레인(FrameContext::frameIndex)마다 슬롯을 하나씩 쓰고, 같은 슬롯은
 * 그 레인의 이전 제출이 fence로 완료된 뒤에만 다시 쓴다. FrameLoop은 frame()
 * 시작에서 해당 레인의 fence를 기다리므로 이 슬롯은 in-flight 제출과 겹치지
 * 않는다. 슬롯 수는 예상 레인 수(보통 2~3)보다 넉넉히 잡되, 실제 버퍼는
 * reserveAll()로 미리 만들거나 그 슬롯을 처음 쓸 때 만든다.
 */
inline constexpr std::size_t kInstanceUploadSlots = kFrameUniformSlots;

/// @brief 시작 시 모든 슬롯에 미리 잡아 두는 인스턴스 capacity이다 (4-D2).
inline constexpr std::uint32_t kInstanceUploadInitialCapacity = 16;

/// @brief 한 프레임에 슬롯에 올린 인스턴스 데이터의 뷰이다.
struct InstanceUploadView {
    /// @brief 슬롯의 인스턴스 버퍼 핸들이다.
    rhi::Buffer buffer{};

    /// @brief 이번 프레임 데이터가 시작하는 바이트 오프셋이다. 지금은 항상 0이다.
    std::uint64_t offset{0};

    /// @brief 인스턴스 하나의 바이트 크기이다.
    std::uint32_t stride{0};

    /// @brief 이번 프레임에 올린 인스턴스 수이다.
    std::uint32_t count{0};

    [[nodiscard]]
    bool valid() const noexcept {
        return buffer.valid() && (count > 0);
    }
};

/// @brief 인스턴스 업로더의 마지막 프레임·할당 통계이다.
struct InstanceUploadStats {
    /// @brief 이번 프레임에 CPU가 복사한 바이트이다. 올릴 데이터가 없으면 0이다.
    std::uint64_t uploadedBytes{0};

    /// @brief 이번 프레임에 올린 인스턴스 수이다.
    std::uint32_t uploadedInstances{0};

    /// @brief 이번 프레임이 쓴 프레임 슬롯 번호이다.
    std::size_t frameSlot{0};

    /// @brief 현재 살아 있는 슬롯 버퍼 수이다.
    std::size_t bufferCount{0};

    /// @brief 현재 살아 있는 슬롯 버퍼의 총 바이트이다.
    std::uint64_t allocatedBytes{0};

    /// @brief 버퍼를 (재)할당한 누적 횟수이다. 프레임마다 늘어나면 안 된다.
    std::uint64_t allocationCount{0};
};

/// @brief frameIndex에 대응하는 슬롯 인덱스를 반환한다.
[[nodiscard]]
constexpr std::size_t instanceUploadSlot(std::uint32_t frameIndex) noexcept {
    return static_cast<std::size_t>(frameIndex) % kInstanceUploadSlots;
}

/**
 * @brief 필요한 인스턴스 수를 담을 슬롯 capacity를 계산한다 (4-D2).
 *
 * 현재 capacity로 충분하면 그대로 반환한다. 부족하면 다음 2의 거듭제곱으로
 * 키운다. 2의 거듭제곱이 32비트를 넘으면 요청 수를 그대로 쓴다.
 * GPU를 건드리지 않으므로 단위 테스트에서 그대로 검증한다.
 */
[[nodiscard]]
std::uint32_t planInstanceSlotCapacity(std::uint32_t currentCapacity, std::uint32_t required) noexcept;

/**
 * @brief 인스턴스 배열을 persistent mapped 슬롯 링에 올린다 (4-D2).
 *
 * 슬롯마다 HostVisible | HostCoherent 버퍼를 한 번 매핑해 두고, 프레임마다
 * memcpy만 한다. 프레임 슬롯은 frameIndex로 정해지며, 호출 전에 FrameLoop이 그
 * 레인의 fence를 기다렸으므로 이전 제출을 덮어쓰지 않는다. 버퍼는 capacity가
 * 부족할 때만 다시 만들고, 프레임마다 새로 할당하지 않는다.
 *
 * @note 값 핸들이 아니라 수명을 가진 객체다. Renderer가 소유한다.
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나만 쓴다.
 */
class InstanceUploader final {
public:
    /// @brief 디바이스에 묶인 빈 업로더를 만든다.
    explicit InstanceUploader(const rhi::Device& device) noexcept;

    /// @brief 남은 슬롯 버퍼를 해제한다. device.waitIdle() 뒤에 부른다.
    ~InstanceUploader();

    InstanceUploader(const InstanceUploader&) = delete;
    InstanceUploader& operator=(const InstanceUploader&) = delete;
    InstanceUploader(InstanceUploader&&) = delete;
    InstanceUploader& operator=(InstanceUploader&&) = delete;

    /**
     * @brief 이번 프레임 인스턴스를 해당 프레임 슬롯에 복사한다.
     *
     * @param[in] frameIndex 이번 프레임의 레인 인덱스(FrameContext::frameIndex).
     * @param[in] instances  올릴 인스턴스 목록. 비어 있으면 아무것도 하지 않는다.
     * @return 올린 데이터의 뷰. 실패하거나 비어 있으면 무효 뷰.
     */
    InstanceUploadView upload(std::uint32_t frameIndex, std::span<const InstanceData> instances);

    /// @brief 올릴 데이터가 없는 프레임의 통계를 갱신한다. GPU·할당은 건드리지 않는다.
    void clearFrame(std::uint32_t frameIndex) noexcept;

    /// @brief 모든 프레임 슬롯에 capacity 이상의 버퍼를 미리 할당한다.
    ///
    /// 기본 데모처럼 작은 인스턴스 수를 렌더 루프 중 할당하면 dzn이 장치를 잃는
    /// 사례가 있어, 첫 프레임 전에 슬롯을 준비한다. 이후 capacity가 커지면
    /// upload()가 같은 크기 규칙으로 다시 할당한다.
    void reserveAll(std::uint32_t capacity);

    /// @brief 모든 슬롯 버퍼를 해제하고 통계를 비운다. 여러 번 불러도 안전하다.
    void destroy() noexcept;

    /// @brief 마지막 upload() / clearFrame()의 통계와 현재 할당 상태이다.
    [[nodiscard]]
    const InstanceUploadStats& stats() const noexcept {
        return stats_;
    }

private:
    struct Slot {
        rhi::BufferAllocation allocation{};
        void* mapped{nullptr};
        std::uint32_t capacity{0};
    };

    void releaseSlot(Slot& slot) noexcept;

    void refreshAllocationStats() noexcept;

    const rhi::Device& device_;
    std::array<Slot, kInstanceUploadSlots> slots_{};
    InstanceUploadStats stats_{};
};

} // namespace nxt::renderer
