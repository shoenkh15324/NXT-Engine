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

/// @brief 업로드 배치 슬롯 수이다. in-flight 프레임보다 넉넉한 16슬롯 링이다.
inline constexpr std::size_t kUploadQueueSlots = kFrameUniformSlots;

/// @brief 업로드 큐 구성이다.
struct UploadQueueDesc {
    /// @brief 업로드 제출에 쓸 큐 역할이다.
    rhi::QueueRole role{rhi::QueueRole::Graphics};

    /// @brief 동시에 유지할 업로드 배치 슬롯 수이다.
    std::uint32_t slots{static_cast<std::uint32_t>(kUploadQueueSlots)};
};

/**
 * @brief 업로드에 쓸 큐 역할을 고른다.
 *
 * transfer 큐 요청이 있고 전용 transfer family가 있으면 Transfer, 아니면 compute 큐
 * 요청이 있고 전용 compute family가 있으면 Compute, 그 밖에는 그래픽스 큐를 재사용한다.
 */
[[nodiscard]]
rhi::QueueRole selectUploadQueueRole(const rhi::DeviceFeatures& features, bool transferQueue,
                                     bool asyncCompute) noexcept;

/// @brief RendererDesc의 큐 플래그와 장치 기능에서 업로드 큐 구성을 만든다.
[[nodiscard]]
UploadQueueDesc makeUploadQueueDesc(const rhi::DeviceFeatures& features, bool transferQueue,
                                    bool asyncCompute) noexcept;

/// @brief 로그·리포트에 쓰는 큐 역할 이름이다.
[[nodiscard]]
const char* uploadQueueRoleName(rhi::QueueRole role) noexcept;

/// @brief batchIndex에 대응하는 업로드 슬롯 번호를 반환한다. slots가 0이면 0이다.
[[nodiscard]]
std::uint32_t uploadQueueSlot(std::uint64_t batchIndex, std::uint32_t slots) noexcept;

/// @brief 한 프레임에 기록할 업로드 큐 지표이다.
struct UploadFrameStats {
    /// @brief 업로드 큐가 활성인지 여부이다.
    bool active{false};

    /// @brief 이번 프레임 업로드 배치를 실제 제출했는지 여부이다.
    bool submitted{false};

    /// @brief 제출에 쓴 큐 역할이다.
    rhi::QueueRole role{rhi::QueueRole::Graphics};

    /// @brief 이번 배치의 CPU 기록·제출 시간(나노초)이다.
    std::uint64_t cpuNs{0};

    /// @brief 마지막으로 완료된 업로드 배치의 GPU 시간(나노초)이다.
    std::uint64_t gpuNs{0};

    /// @brief 업로드 슬롯 fence 대기로 CPU가 멈춘 시간(나노초)이다.
    std::uint64_t waitNs{0};

    /// @brief 이번 배치가 올린 staging 바이트 수이다.
    std::uint64_t bytes{0};

    /// @brief 이번 배치의 업로드 요청 수이다.
    std::uint32_t uploads{0};

    /// @brief gpuNs가 timestamp로 측정됐는지 여부이다.
    bool gpuTimed{false};
};

/// @brief 업로드 큐의 누적·현재 상태 통계이다.
struct UploadQueueStats {
    bool active{false};
    rhi::QueueRole role{rhi::QueueRole::Graphics};
    std::uint32_t slots{0};
    std::uint64_t submittedBatches{0};
    std::uint64_t completedBatches{0};
    std::uint64_t totalUploadedBytes{0};
    std::uint64_t pendingStagingBytes{0};
    std::uint64_t peakPendingStagingBytes{0};
    std::uint32_t pendingStagingBuffers{0};
    std::uint64_t stagingAllocationCount{0};
    std::uint64_t waitNs{0};
    std::uint64_t lastGpuNs{0};
    bool lastGpuTimed{false};
};

/**
 * @brief staging 업로드를 배치로 묶어 비동기 큐에 제출하는 큐이다 (5-C2).
 *
 * 업로더는 beginEncoder()로 열린 command buffer에 복사·배리어를 기록하고
 * adoptStaging()으로 staging 수명을 큐에 맡긴다. flush()가 배치를 한 번 제출하고
 * 그래픽스 제출이 기다릴 semaphore를 신호한다. 슬롯 fence가 신호되면 staging을
 * 해제하므로 업로드 중인 staging을 다른 쪽이 덮어쓰지 않는다.
 *
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 */
class AsyncUploadQueue final {
public:
    explicit AsyncUploadQueue(const rhi::Device& device, const UploadQueueDesc& desc);
    ~AsyncUploadQueue();

    AsyncUploadQueue(const AsyncUploadQueue&) = delete;
    AsyncUploadQueue& operator=(const AsyncUploadQueue&) = delete;
    AsyncUploadQueue(AsyncUploadQueue&&) = delete;
    AsyncUploadQueue& operator=(AsyncUploadQueue&&) = delete;

    [[nodiscard]]
    bool active() const noexcept {
        return active_;
    }

    [[nodiscard]]
    rhi::QueueRole role() const noexcept {
        return role_;
    }

    /**
     * @brief 현재 열린 업로드 배치의 encoder를 반환한다.
     *
     * 아직 배치가 없으면 다음 슬롯을 잡아 command buffer를 시작하고 timestamp
     * 시작점을 기록한다. 슬롯의 이전 제출이 끝나지 않았으면 fence를 기다린다.
     */
    [[nodiscard]]
    rhi::CommandEncoder* beginEncoder();

    /// @brief staging buffer를 현재 배치 슬롯에 귀속한다. fence 신호 뒤 큐가 해제한다.
    void adoptStaging(rhi::BufferAllocation staging, std::uint64_t bytes);

    /// @brief 현재 배치의 CPU 기록 시간(나노초)을 누적한다.
    void addCpuNs(std::uint64_t ns) noexcept;

    /// @brief 현재 배치의 업로드 요청 수와 바이트를 누적한다.
    void noteUpload(std::uint32_t count, std::uint64_t bytes) noexcept;

    /**
     * @brief 현재 배치를 제출하고 이번 프레임 지표를 반환한다.
     *
     * @param[in] signalSemaphore 배치 완료를 신호할 semaphore. 이번 프레임 그래픽스 제출이 기다린다.
     */
    [[nodiscard]]
    UploadFrameStats flush(const rhi::Semaphore& signalSemaphore);

    [[nodiscard]]
    UploadQueueStats stats() const noexcept;

    /// @brief 남은 staging·command buffer·fence·query pool을 해제한다. 여러 번 불러도 안전하다.
    void destroy() noexcept;

private:
    struct Slot {
        rhi::CommandBuffer commandBuffer{};
        rhi::Fence fence{};
        rhi::TimestampQueryPool timestamps{};
        std::vector<rhi::BufferAllocation> staging{};
        bool inFlight{false};
        bool open{false};
        std::uint64_t stagingBytes{0};
        std::uint64_t batchCpuNs{0};
        std::uint64_t batchBytes{0};
        std::uint64_t batchUploads{0};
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
    UploadQueueStats stats_{};
};

} // namespace nxt::renderer
