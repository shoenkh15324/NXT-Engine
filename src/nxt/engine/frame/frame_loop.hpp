#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/core/time/time.hpp>
#include <nxt/engine/frame/frame_stats.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <optional>
#include <vector>

namespace nxt::engine {

/**
 * @brief RHI 타입을 짧게 쓰기 위한 별칭이다.
 *
 * 헤더에서 using namespace를 전개하면 이 헤더를 include하는 모든 TU에 rhi의 이름이
 * 풀린다. 공개 계약인 헤더에서는 이름 하나만 노출하고 타입은 rhi::로 한정한다.
 */
namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief 한 프레임에 그릴 대상이다.
 *
 * renderer는 swapchain을 모른다. 그래서 프레임 루프가 swapchain에서 꺼낸 값을 이
 * 구조체로 넘긴다 (frame.md §3). 값 핸들이므로 복사 비용이 없다.
 */
struct FrameTarget {
    /// @brief 이번 프레임의 색 부착물이다. swapchain 이미지의 view이다.
    rhi::ImageView color;

    /// @brief color view가 가리키는 실제 swapchain 이미지이다. 카피 패스(4-A4)의 blit 대상이다.
    rhi::Image colorImage;

    /// @brief color의 픽셀 형식이다. swapchain.format()이 준 값이다.
    rhi::Format colorFormat = rhi::Format::Undefined;

    /// @brief 이번 프레임의 깊이 부착물이다. 프레임 루프가 만든 깊이 이미지의 view이다.
    rhi::ImageView depth;

    /// @brief depth view가 가리키는 실제 깊이 이미지이다. 그리드 패스의 깊이 배리어 대상이다.
    rhi::Image depthImage;

    /// @brief depth의 픽셀 형식이다. 깊이 이미지를 만들 때 쓴 형식이다.
    rhi::Format depthFormat = rhi::Format::Undefined;

    /// @brief 렌더 영역의 크기다. swapchain.extent()가 준 값이다.
    rhi::Extent2D extent;

    /// @brief 지금 사용 중인 프레임 레인 인덱스다. 지연 파괴에 이 값을 넣는다.
    std::uint32_t frameIndex = 0;

    /// @brief 제출된 지금까지의 프레임 번호다 (6-A3). 레인과 달리 단조 증가한다.
    ///        프레임 사이에 상태를 잇는 링 슬롯(입자 상태 체이닝)을 고르는 데 쓴다.
    std::uint64_t frameNumber = 0;

    /// @brief 이번 프레임 레인의 timestamp query pool이다 (4-C4).
    rhi::TimestampQueryPool timestamps{};

    /// @brief 이번 프레임 업로드 배치가 신호할 프레임 레인 세마포어이다 (5-C2).
    rhi::Semaphore uploadSemaphore{};

    /// @brief 이번 프레임 compute 패스가 신호할 프레임 레인 세마포어 (5-C3).
    rhi::Semaphore computeSemaphore{};
};

/**
 * @brief 한 프레임의 색상 캡처이다 (3-D0-2). 4바이트 픽셀이다.
 */
struct CapturedFrame {
    /// @brief 캡처 크기이다.
    rhi::Extent2D extent{};

    /// @brief 스왑체인 픽셀 형식이다.
    rhi::Format format = rhi::Format::Undefined;

    /// @brief 행 우선 픽셀 바이트이다. 크기는 width * height * 4 이다.
    std::vector<std::byte> pixels;
};

/**
 * @brief 한 프레임에 그릴 내용을 기록하는 함수다.
 *
 * A6 시점에는 renderer가 없으므로 함수로 받는다. 0-C에서 renderer::Renderer가 생기면
 * 그 record()를 감싼 함수를 넘긴다 — 프레임 루프는 무엇을 그리는지 몰라도 된다.
 *
 * @note encoder만 받는다. Device와 CommandBuffer를 직접 주면 renderer가 GPU 상태를
 *       만질 수 있게 되고, "렌더러는 Vulkan을 모른다"는 경계가 무너진다 (frame.md §3).
 *
 * @return 이 프레임에 기록한 draw call 수. FrameStats가 그대로 집계한다.
 */
using RecordFunction = std::function<std::uint32_t(rhi::CommandEncoder& encoder, const FrameTarget& target)>;

/**
 * @brief 그래픽스 프레임 기록 직전에 실행할 업로드 제출 콜백 결과이다 (5-C2).
 */
struct UploadSubmission {
    /// @brief 이번 프레임 그래픽스 제출이 기다릴 업로드 완료 세마포어이다.
    rhi::Semaphore waitSemaphore{};

    /// @brief 이번 프레임 업로드 지표이다.
    FrameUploadSample sample{};
};

/**
 * @brief 업로드 배치를 제출하는 콜백이다 (5-C2).
 *
 * FrameLoop이 acquire 직후, 그래픽스 command buffer 기록 전에 호출한다.
 * 반환된 waitSemaphore는 그래픽스 submit의 uploadWaitSemaphore로 연결된다.
 */
using UploadFlushFunction = std::function<UploadSubmission(const FrameTarget& target)>;

/// @brief compute 제출 결과와 그래픽스 submit이 기다릴 세마포어다 (5-C3).
struct ComputeSubmission {
    rhi::Semaphore waitSemaphore{};
    FrameComputeSample sample{};
};

/// @brief 그래픽스 submit 직전 compute 패스를 제출하는 콜백이다 (5-C3).
using ComputeFlushFunction = std::function<ComputeSubmission(const FrameTarget& target)>;

/**
 * @brief acquire → record → submit → present를 매 프레임 실행하는 루프다.
 *
 * "무엇을 그릴지"는 모르고 "언제"만 정한다 (frame.md §2). 프레임 레인 수는 swapchain
 * 이미지 개수이고, 레인마다 fence·command buffer·acquire semaphore를 하나씩 둔다.
 * present semaphore는 프레임이 아니라 **이미지 인덱스**로 색인하므로 이미지 개수만큼
 * 따로 둔다 (frame.md §5).
 *
 * @note create()가 만들고 unique_ptr이 파괴한다. 직접 만들지 않는다.
 * @note 소유권: 이 객체는 프레임 레인 자원(command buffer · encoder · fence · semaphore)과
 *       깊이 이미지 · view, 지연 파괴 목록을 소유한다. Device와 Swapchain은 빌려 쓴다 —
 *       둘 다 이 객체보다 오래 살아야 한다.
 * @note Thread safety: thread-safe하지 않다. 프레임 루프는 하나의 스레드에서 돈다.
 */
class FrameLoop final {
public:
    /// @brief 깊이 버퍼의 형식이다. swapchain 형식과 무관하게 하나로 고정한다.
    ///
    /// FrameTarget.depthFormat과 renderer의 파이프라인이 같은 값을 써야 한다.
    /// 그래서 한 곳에서만 정하고 밖에서도 읽을 수 있게 공개한다.
    ///
    /// 깊이 전용 D32_SFLOAT 대신 D32_SFLOAT_S8_UINT를 쓴다. 스텐실은 아직 쓰지 않지만,
    /// WSLg의 Vulkan-on-D3D12 드라이버(dzn)가 D32_SFLOAT 깊이 부착물을 render pass에서
    /// clear할 때 GPU를 멈춘다(디바이스 로스트). 같은 32비트 깊이 정밀도를 유지하면서
    /// 그 경로를 피하려면 이 형식이어야 한다.
    static constexpr rhi::Format kDepthFormat = rhi::Format::D32SFloatS8Uint;

    /// @brief frame()이 돌려주는 결과다.
    enum class Status : std::uint8_t {
        /// @brief 제출과 제시까지 끝났다.
        Presented,

        /// @brief swapchain이 낡았다. recreate()를 부른 뒤 다음 프레임에 다시 시도한다.
        OutOfDate,
    };

    /**
     * @brief 프레임 레인을 만들고 루프를 준비한다.
     *
     * @param[in] device    프레임 레인 자원을 만들 디바이스.
     * @param[in] swapchain 제시할 대상. 창 크기가 바뀌면 recreate()로 함께 갱신한다.
     * @param[in] record    매 프레임 그릴 내용을 기록하는 함수. 비어 있으면 안 된다.
     * @return 만들어진 프레임 루프.
     */
    [[nodiscard]]
    static std::unique_ptr<FrameLoop> create(const rhi::Device& device, rhi::Swapchain& swapchain,
                                             RecordFunction record, UploadFlushFunction uploadFlush = {},
                                             ComputeFlushFunction computeFlush = {});

    /// @brief 남은 지연 파괴를 비우고 프레임 레인을 파괴한다. GPU 사용이 끝난 뒤여야 한다.
    ~FrameLoop();

    FrameLoop(const FrameLoop&) = delete;
    FrameLoop& operator=(const FrameLoop&) = delete;

    /**
     * @brief 프레임 하나를 실행한다.
     *
     * 순서는 고정이다 (frame.md §4, §5, §9).
     *
     *   1. 이 레인의 fence를 기다린다 (백프레시)
     *   2. 그 프레임이 마지막으로 쓴 리소스를 실제로 파괴한다
     *   3. acquire로 이미지를 하나 얻는다
     *   4. 그 이미지에 그릴 내용을 기록한다
     *   5. 제출하고 화면에 제시한다
     *
     * @return Presented면 다음 프레임을 바로 실행해도 된다. OutOfDate면 recreate()를
     *         부른 뒤 다시 부른다.
     *
     * @note 최소화 상태에서는 acquire가 계속 실패한다. 창에 그릴 영역이 없으면 이
     *       함수를 부르지 않는다.
     */
    [[nodiscard]]
    Status frame();

    /**
     * @brief 창 크기에 맞춰 swapchain과 프레임 레인을 함께 다시 만든다.
     *
     * 리사이즈 순서를 이 함수가 지킨다 (frame.md §6): in-flight fence를 모두 기다리고,
     * device를 idle로 만든 뒤, 레인을 버리고 swapchain을 재생성하고, 레인을 새로 만든다.
     *
     * @param[in] extent 최신 창의 픽셀 크기. surface가 크기를 알려 주지 않는 Wayland에서
     *                   swapchain이 이 값을 쓴다. Win32는 surface의 currentExtent를 쓴다.
     *
     * @note 이미지 개수가 같아도 레인을 다시 만든다. present가 실패하면 그 semaphore의
     *       wait이 수행되지 않아 신호된 채 남을 수 있고, 남은 신호를 물려받으면 다음
     *       제출이 거부되기 때문이다.
     * @note 최소화처럼 그릴 영역이 없으면 swapchain이 바뀌지 않는다. 그래도 레인은
     *       새로 만든다 — 이전 상태를 물려받지 않는 편이 단순하다.
     */
    void recreate(rhi::Extent2D extent);

    /**
     * @brief 지연 파괴 목록을 반환한다. renderer가 리소스를 맡길 때 쓴다.
     *
     * frameIndex와 함께 넘기면 이 루프가 그 프레임의 fence 신호 뒤에 파괴한다
     * (frame.md §9).
     */
    [[nodiscard]]
    rhi::ResourceDeletion& deletion() noexcept;

    /**
     * @brief 가장 최근에 제출한 프레임의 레인 인덱스를 반환한다.
     *
     * 아직 제출한 프레임이 없으면 nullopt이다. 2-C4 지연 파괴에서
     * "마지막으로 그 자원을 쓴 프레임"을 대표하는 인덱스로 쓴다.
     */
    [[nodiscard]]
    std::optional<std::uint32_t> lastSubmittedFrameIndex() const noexcept;

    /**
     * @brief 프레임 지표를 반환한다.
     *
     * 엔진이 1초마다 summary()를 읽고 clear()한다. FrameLoop는 로그를 찍지 않는다 —
     * 로그 I/O가 측정 대상에 섞이면 안 되기 때문이다 (phase1.md §5.6).
     */
    [[nodiscard]]
    FrameStats& stats() noexcept;

    /**
     * @brief 표본을 모두 버리고 워밍업을 새 값으로 다시 시작한다.
     *
     * 벤치마크 모드가 `--warmup`을 적용할 때 프레임을 실행하기 전에 부른다.
     * in-flight 프레임이 없을 때만 부른다 — 대기 중인 표본은 버려진다.
     *
     * @param[in] warmupFrames 측정 전에 버릴 표본 수.
     */
    void resetStats(std::size_t warmupFrames) noexcept;

    /**
     * @brief in-flight fence를 기다려 아직 통계에 들어가지 않은 표본을 넣는다.
     *
     * 표본은 레인을 다시 쓸 때(fence 신호 뒤) 통계에 들어간다. 그래서 마지막
     * 레인 수만큼의 표본은 남아 있다. 벤치마크가 종료 직후 summary()를 읽기 전에
     * 이 함수를 불러야 마지막 프레임들이 빠지지 않는다.
     */
    void flushStats();

    /**
     * @brief CPU 구간 계측을 켜고 끈다.
     *
     * 끄면 `NXT_PROFILE_SCOPE`가 시각을 읽지 않고 돌아간다. 켜면 record · submit
     * 구간이 FrameStats의 구간 통계에 다시 들어간다. 1-C5는 같은 워크로드에서
     * 켜고 끈 실행의 cpu frame p50을 비교해 오버헤드를 잰다.
     *
     * @param[in] enabled true면 다음 beginFrame()부터 표본을 남긴다.
     *
     * @note 프레임 루프 스레드에서만 부른다. 끄는 것은 즉시 적용되고, 켜는 것은
     *       다음 프레임의 beginFrame()부터 적용된다.
     */
    void setProfilerEnabled(bool enabled) noexcept;

    /// @brief CPU 구간 계측이 켜져 있는지 반환한다.
    [[nodiscard]]
    bool profilerEnabled() const noexcept;

    /// @brief 다음 'frame()' 제출에서 색상을 스테이징 버퍼로 복사한다.
    void requestCapture() noexcept {
        captureRequested_ = true;
    }

    /**
     * @brief 캡처를 바이트로 꺼낸다. 준비 전이면 nullopt이다.
     *
     * @note 캡처 레인의 fence를 기다린 뒤 매핑하므로 안전하다.
     */
    [[nodiscard]]
    std::optional<CapturedFrame> takeCapturedFrame();

private:
    FrameLoop(const rhi::Device& device, rhi::Swapchain& swapchain, RecordFunction record,
              UploadFlushFunction uploadFlush, ComputeFlushFunction computeFlush);

    /// @brief 이미지 개수만큼 프레임 레인을 만든다.
    void createFrames();

    /// @brief 프레임 레인을 모두 파괴한다.
    void destroyFrames();

    /// @brief swapchain 크기에 맞는 깊이 이미지와 view를 만든다.
    void createDepthTarget();

    /// @brief 깊이 view와 이미지를 파괴한다. view를 먼저 지운다.
    void destroyDepthTarget();

    /// @brief in-flight fence를 모두 기다린다. 리사이즈와 종료 경로가 쓴다.
    void waitAllFences();

    /**
     * @brief fence가 신호된 레인의 표본에 GPU 시간을 채워 통계에 넣는다.
     *
     * @param[in] frameIndex 표본을 꺼낼 레인.
     * @param[in] timestamps 그 레인의 timestamp pool.
     */
    void completePendingSample(std::uint32_t frameIndex, const rhi::TimestampQueryPool& timestamps);

    /**
     * @brief 이번 프레임의 표본을 저장한다. GPU 시간은 다음에 이 레인을 쓸 때 채운다.
     *
     * CPU 구간 표본은 여기서 profiler에서 복사한다.
     *
     * @param[in] frameIndex 표본을 둘 레인.
     * @param[in] sample     CPU 시간·fence 대기·draw 수를 채운 표본.
     */
    void storePendingSample(std::uint32_t frameIndex, FrameSample sample) noexcept;

    /**
     * @brief 캡처 요청이 있으면 제시 전에 색상을 스테이징 버퍼로 복사한다.
     *
     * 복사도 같은 제출 안에 있어 present semaphore가 복사까지 기다린다 (3-D0-2).
     */
    void recordCapture(rhi::CommandEncoder& encoder, std::uint32_t imageIndex, std::uint32_t frameIndex);

    /// @brief 캡처용 스테이징 버퍼를 extent에 맞게 보장한다.
    void ensureCaptureBuffer(rhi::Extent2D extent);

    /// @brief 캡처 스테이징 버퍼를 파괴한다.
    void destroyCaptureBuffer() noexcept;

    /// @brief 한 레인의, 아직 GPU 시간을 못 채운 표본이다.
    struct PendingFrameSample {
        /// @brief 채울 표본이다. valid가 false면 쓰지 않는다.
        FrameSample sample{};

        /// @brief 이 표본이 유효한지 여부이다.
        bool valid{false};
    };

    /// @brief 프레임 루프가 소유하는 깊이 이미지이다. swapchain 크기가 바뀌면 다시 만든다.
    rhi::ImageAllocation depthImage_{};

    /// @brief depthImage_의 view이다. FrameTarget으로 넘긴다.
    rhi::ImageView depthView;

    /// @brief 프레임 레인 자원을 만드는 디바이스. 이 객체보다 오래 산다.
    const rhi::Device& device_;

    /// @brief 제시할 대상. 이 객체보다 오래 산다.
    rhi::Swapchain& swapchain_;

    RecordFunction record_;
    /// @brief 매 프레임 그릴 내용을 기록하는 함수.

    /// @brief acquire 직후 업로드 배치를 제출하는 콜백이다 (5-C2).
    UploadFlushFunction uploadFlush_;

    /// @brief 그래픽스 submit 직전 compute 패스를 제출하는 콜백이다 (5-C3).
    ComputeFlushFunction computeFlush_;

    /// @brief 지연 파괴 목록. 이 객체가 소유한다.
    std::unique_ptr<rhi::ResourceDeletion> deletion_;

    /// @brief 레인마다 하나씩 있는 command buffer. 매 프레임 다시 기록한다.
    std::vector<rhi::CommandBuffer> commandBuffers_;

    /// @brief 레인마다 하나씩 있는 encoder. 기록이 끝나도 버리지 않고 재사용한다.
    std::vector<std::unique_ptr<rhi::CommandEncoder>> encoders_;

    /// @brief 레인마다 하나씩 있는 fence. 백프레시와 지연 파괴의 근거다.
    std::vector<rhi::Fence> fences_;

    /// @brief 레인마다 하나씩 있는 acquire semaphore. 프레임 인덱스로 색인한다.
    std::vector<rhi::Semaphore> acquireSemaphores_;

    /// @brief 이미지마다 하나씩 있는 present semaphore. 이미지 인덱스로 색인한다.
    std::vector<rhi::Semaphore> presentSemaphores_;

    /// @brief 레인마다 하나씩 있는 업로드 완료 semaphore (5-C2). 프레임 인덱스로 색인한다.
    std::vector<rhi::Semaphore> uploadSemaphores_;

    /// @brief 레인마다 하나씩 있는 compute 완료 semaphore (5-C3).
    std::vector<rhi::Semaphore> computeSemaphores_;

    /// @brief 현재 프레임 레인 수. swapchain 이미지 개수와 같다.
    std::uint32_t imageCount_ = 0;

    /// @brief 지금 사용할 레인. frame()이 끝나면 다음 레인으로 넘어간다.
    std::uint32_t frameIndex_ = 0;

    /// @brief 제출한 프레임 수이다 (6-A3). 레인 재생성 뒤에도 이어진다.
    std::uint64_t frameNumber_ = 0;

    /// @brief 레인마다 timestamp 두 개(start - end)를 담는 query pool이다.
    std::vector<rhi::TimestampQueryPool> timestampPools_;

    /// @brief 레인마다 하나씩 있는, GPU 시간을 기다리는 표본이다.
    std::vector<PendingFrameSample> pendingSamples_;

    /// @brief 최근 프레임 지표를 모은다.
    FrameStats stats_;

    /// @brief CPU 구간 계측기이다. 생성자에서 현재 스레드에 등록한다.
    core::diag::Profiler profiler_;

    /// @brief timestamp query 지원 여부이다. 미지원이면 fence wait로 근사한다.
    bool timestampsSupported_{false};

    /// @brief frame()에서 한 번이라도 제출했는지 여부이다.
    bool hasSubmitted_{false};

    /// @brief 다음 프레임에서 캡처할지 여부이다.
    bool captureRequested_{false};

    /// @brief 스테이징 버퍼에 캡처가 있는지 여부이다.
    bool captureReady_{false};

    /// @brief 캡처를 쓴 레인이다. fence 대기용이다.
    std::uint32_t captureLane_{0};

    /// @brief 캡처 크기이다.
    rhi::Extent2D captureExtent_{};

    /// @brief 캡처 형식이다.
    rhi::Format captureFormat_ = rhi::Format::Undefined;

    /// @brief 캡처 스테이징 버퍼이다.
    rhi::BufferAllocation captureBuffer_{};

    /// @brief 캡처 스테이징 버퍼의 현재 바이트 수이다.
    std::uint64_t captureBufferBytes_{0};
};

} // namespace nxt::engine
