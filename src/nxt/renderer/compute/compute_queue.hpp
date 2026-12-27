#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <nxt/core/time/time.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief compute 배치 슬롯 수. in-flight 프레임보다 넉넉한 16슬롯 링이다.
inline constexpr std::size_t kComputeQueueSlots = kFrameUniformSlots;

struct ComputeQueueDesc {
    /// @brief compute command buffer를 제출할 큐. 전용 family가 없으면 Graphics로 폴백한다.
    rhi::QueueRole role{rhi::QueueRole::Graphics};

    /// @brief 동시에 열 수 있는 compute 배치 슬롯 수.
    std::uint32_t slots{static_cast<std::uint32_t>(kComputeQueueSlots)};
};

/// @brief asyncCompute 요청과 전용 compute family 유무로 compute 제출 큐를 고른다.
[[nodiscard]]
rhi::QueueRole selectComputeQueueRole(const rhi::DeviceFeatures& features, bool asyncCompute) noexcept;

/// @brief DeviceFeatures와 --async-compute 값으로 compute queue 구성을 만든다.
[[nodiscard]]
ComputeQueueDesc makeComputeQueueDesc(const rhi::DeviceFeatures& features, bool asyncCompute) noexcept;

/// @brief 로그·리포트에 남는 큐 역할 이름.
[[nodiscard]]
const char* computeQueueRoleName(rhi::QueueRole role) noexcept;

/// @brief batchIndex에 해당하는 compute 슬롯 번호. slots가 0이면 0이다.
[[nodiscard]]
std::uint32_t computeQueueSlot(std::uint64_t batchIndex, std::uint32_t slots) noexcept;

/// @brief 한 프레임의 compute 제출·완료 지표.
struct ComputeFrameStats {
    /// @brief compute 큐가 활성화되어 있는지.
    bool active{false};

    /// @brief 이번 flush에서 실제 제출이 있었는지.
    bool submitted{false};

    /// @brief command buffer가 제출된 큐 역할.
    rhi::QueueRole role{rhi::QueueRole::Graphics};

    /// @brief 이번 compute 배치 CPU 기록·제출 시간(ns). 세마포어 대기 시간은 waitNs로 분리한다.
    std::uint64_t cpuNs{0};

    /// @brief 마지막으로 완료된 compute 배치 GPU 시간(ns). 타임스탬프가 없으면 0이다.
    std::uint64_t gpuNs{0};

    /// @brief compute 슬롯 fence를 기다리며 CPU가 멈춘 시간(ns).
    std::uint64_t waitNs{0};

    /// @brief 이번에 제출한 dispatch 수.
    std::uint32_t dispatches{0};

    /// @brief gpuNs가 timestamp로 측정되었는지.
    bool gpuTimed{false};
};

/// @brief compute 큐의 누적 상태.
struct ComputeQueueStats {
    bool active{false};
    rhi::QueueRole role{rhi::QueueRole::Graphics};
    std::uint32_t slots{0};
    std::uint64_t submittedBatches{0};
    std::uint64_t completedBatches{0};
    std::uint64_t totalDispatches{0};
    std::uint64_t waitNs{0};
    std::uint64_t lastGpuNs{0};
    bool lastGpuTimed{false};
};

/**
 * @brief compute 패스를 별도 command buffer에 기록·제출하고 완료 세마포어와 GPU 시간을 관리한다.
 *
 * compute 큐 제출·세마포어 대기·`compute ms` 계측을 5-C3 공통 경로로 제공한다.
 * 5-C4의 GPU 컬링과 비동기 간접 인수 작성도 이 경로를 재사용한다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 사용한다.
 */
class AsyncComputeQueue final {
public:
    explicit AsyncComputeQueue(const rhi::Device& device, const ComputeQueueDesc& desc);
    ~AsyncComputeQueue();

    AsyncComputeQueue(const AsyncComputeQueue&) = delete;
    AsyncComputeQueue& operator=(const AsyncComputeQueue&) = delete;
    AsyncComputeQueue(AsyncComputeQueue&&) = delete;
    AsyncComputeQueue& operator=(AsyncComputeQueue&&) = delete;

    [[nodiscard]]
    bool active() const noexcept {
        return active_;
    }

    [[nodiscard]]
    rhi::QueueRole role() const noexcept {
        return role_;
    }

    /**
     * @brief compute 패스를 기록할 encoder를 반환한다.
     *
     * 아직 열린 배치가 없으면 다음 슬롯을 고르고 command buffer를 시작한다.
     * 슬롯이 이전 제출로 in-flight이면 fence를 기다린 뒤 재사용한다.
     */
    [[nodiscard]]
    rhi::CommandEncoder* beginEncoder();

    /// @brief 현재 배치에 dispatch 수를 누적한다.
    void noteDispatch(std::uint32_t count = 1) noexcept;

    /**
     * @brief 현재 compute 배치를 제출하고 이번 프레임 통계를 반환한다.
     *
     * @param[in] signalSemaphore 제출 완료를 그래픽스 제출에 알릴 세마포어.
     */
    [[nodiscard]]
    ComputeFrameStats flush(const rhi::Semaphore& signalSemaphore);

    [[nodiscard]]
    ComputeQueueStats stats() const noexcept;

    /// @brief command buffer·fence·timestamp pool을 모두 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    struct Slot {
        rhi::CommandBuffer commandBuffer{};
        rhi::Fence fence{};
        rhi::TimestampQueryPool timestamps{};
        bool inFlight{false};
        bool open{false};
        std::uint64_t batchCpuNs{0};
        std::uint32_t dispatchCount{0};
    };

    void reapCompleted() noexcept;
    void finishSlot(Slot& slot) noexcept;

    const rhi::Device& device_;
    rhi::QueueRole role_{rhi::QueueRole::Graphics};
    bool active_{false};
    bool destroyed_{false};
    std::uint32_t slots_{0};
    std::vector<Slot> slotStates_;
    std::uint64_t nextBatchIndex_{0};
    Slot* openSlot_{nullptr};
    std::unique_ptr<rhi::CommandEncoder> encoder_{};
    std::uint64_t frameWaitNs_{0};
    std::uint64_t lastGpuNs_{0};
    bool lastGpuTimed_{false};
    ComputeQueueStats stats_{};
};

} // namespace nxt::renderer
