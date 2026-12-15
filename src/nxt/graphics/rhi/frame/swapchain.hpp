#pragma once

#include <cstdint>
#include <memory>
#include <nxt/graphics/rhi/common/enums.hpp>
#include <nxt/graphics/rhi/common/types.hpp>
#include <nxt/graphics/rhi/core/instance.hpp>
#include <nxt/graphics/rhi/frame/semaphore.hpp>
#include <nxt/graphics/rhi/resource/image.hpp>
#include <optional>

namespace nxt::graphics::rhi {

class Device;

/**
 * @brief Swapchain을 만드는 데 필요한 설정이다.
 *
 * 크기·이미지 개수·픽셀 형식은 넣지 않는다. 전부 Surface의 capabilities에서
 * backend가 고른다 — 프레임 레인 수는 이미지 개수이고(트리플 버퍼링, frame.md §5),
 * 형식은 렌더 패스가 format()으로 같은 값을 조회해 쓴다. 호출자가 정할 것은
 * present 방식뿐이다.
 */
struct SwapchainDesc {
    /// @brief 그릴 대상 창이야. 유효한 Surface여야 한다.
    Surface surface;

    /// @brief 화면에 제시하는 방식. 기본값이 Fifo이다.
    PresentMode presentMode = PresentMode::Fifo;

    /// @brief surface가 extent를 정하지 않을 때 쓸 창의 픽셀 크기이다.
    ///
    /// Win32처럼 currentExtent에 창 크기를 채워 주는 surface에서는 무시된다.
    /// Wayland는 currentExtent를 미지정(0xFFFFFFFF)으로 두므로, 이 값을
    /// minImageExtent·maxImageExtent 안으로 제한해 쓴다.
    Extent2D extent{};
};

/**
 * @brief 화면에 제시할 이미지들을 순환시키는 객체이다.
 *
 * acquire로 이미지를 하나 얻고, 그 이미지에 그린 뒤, present로 화면에 내보낸다.
 * 이미지와 image view는 swapchain이 소유하며, 창 크기가 바뀌면 함께 다시 만들어진다
 * (frame.md §4, §6).
 *
 * @note 값 핸들이 아니라 추상 클래스인 이유는 vk 핸들 외에 자체 상태를 들고 있기
 *       때문이다 — 픽셀 형식, 이미지 개수, image view 배열 (phase0.md
 *       "RHI 타입은 두 패턴").
 * @note 소유권: 이 객체가 이미지와 view를 소유한다. Device와 Surface보다 먼저
 *       파괴해야 한다 — Surface가 사라지면 그 위에 만든 swapchain도 더 이상
 *       제시할 수 없다 (instance.hpp).
 * @note Thread safety: thread-safe하지 않다. acquire · present · recreate는 같은
 *       스레드에서 순서대로 부른다.
 */
class Swapchain {
public:
    virtual ~Swapchain() = default;

    /**
     * @brief Vulkan swapchain을 만든다.
     *
     * minImageCount는 3(트리플 버퍼링)이고 present mode는 desc가 정한다
     * (frame.md §5). 형식과 크기는 Surface의 capabilities에서 고른다.
     *
     * @param[in] device swapchain을 만들 디바이스. GPU 객체는 디바이스를 첫 인자로
     *                   받는다 (phase0.md A5).
     * @param[in] desc surface와 present 방식.
     * @return 만들어진 swapchain.
     */
    [[nodiscard]]
    static std::unique_ptr<Swapchain> create(const Device& device, const SwapchainDesc& desc);

    /**
     * @brief 다음에 그릴 이미지를 얻는다.
     *
     * 반환된 시점부터 GPU가 그 이미지에 쓸 수 있으므로 present 전까지 다른 곳에서
     * 쓰면 안 된다 (frame.md §4).
     *
     * @param[in] signalSemaphore 이 이미지가 사용 가능해지면 신호할 semaphore.
     *                             submit이 이 semaphore를 기다린다.
     * @return 이미지 인덱스. nullopt면 swapchain이 낡아 recreate()가 필요하다.
     *
     * @note 이 semaphore는 프레임 인덱스로 색인한다. present용 semaphore의
     *       색인 기준(이미지 인덱스)과 다르다 (frame.md §5).
     */
    [[nodiscard]]
    virtual std::optional<std::uint32_t> acquireNextImage(const Semaphore& signalSemaphore) = 0;

    /**
     * @brief 그린 이미지를 화면에 제시한다.
     *
     * @param[in] imageIndex   acquireNextImage()가 돌려준 인덱스.
     * @param[in] waitSemaphore 이 이미지에 대한 GPU 작업이 끝나면 신호되는 semaphore.
     * @return 제시에 성공하면 true. false면 swapchain이 낡아 recreate()가 필요하다.
     *
     * @note present용 semaphore는 이미지 인덱스로 색인한다. vkQueuePresentKHR가
     *       fence를 신호하지 않아 프레임 인덱스로는 안전을 보장할 수 없다
     *       (frame.md §5).
     */
    [[nodiscard]]
    virtual bool present(std::uint32_t imageIndex, const Semaphore& waitSemaphore) = 0;

    /**
     * @brief 지정한 이미지의 view를 반환한다. 렌더 패스의 color attachment로 쓴다.
     *
     * @param[in] imageIndex 0 이상 imageCount() 미만인 인덱스.
     * @return 그 이미지의 view.
     */
    [[nodiscard]]
    virtual ImageView imageView(std::uint32_t imageIndex) const = 0;

    /**
     * @brief 지정한 이미지의 핸들을 반환한다. 프레임 캡처의 복사 원본이다
     *
     * @param[in] imageIndex 0 이상 iamgeCount() 미만의 인덱스.
     * @return 그 이미지의 핸들. 소유권은 swapchain에 있다.
     */
    [[nodiscard]]
    virtual Image image(std::uint32_t imageIndex) const = 0;

    /**
     * @brief 이미지의 픽셀 형식을 반환한다.
     *
     * 렌더 패스의 color attachment 형식은 이 값과 같아야 한다.
     */
    [[nodiscard]]
    virtual Format format() const noexcept = 0;

    /**
     * @brief 이미지 개수를 반환한다.
     *
     * 프레임 레인 수와 present용 semaphore 배열의 크기가 이 값이다 (frame.md §5).
     */
    [[nodiscard]]
    virtual std::uint32_t imageCount() const noexcept = 0;

    /// @brief 현재 이미지의 크기를 반환한다.
    [[nodiscard]]
    virtual Extent2D extent() const noexcept = 0;

    /**
     * @brief swapchain 이미지를 transfer dst로 쓸 수 있는지 반환한다 (4-A4).
     *
     * surface의 supportedUsageFlags에 TransferDst가 있을 때만 true이다. 다중 패스
     * 경로는 offscreen 색을 이 이미지로 blit하므로, false면 렌더러가 직접 그리는
     * 경로를 유지한다.
     */
    [[nodiscard]]
    virtual bool supportsTransferDst() const noexcept = 0;

    /**
     * @brief 창 크기에 맞춰 swapchain과 image view들을 다시 만든다.
     *
     * 창 크기가 바뀌면 swapchain이 무효가 된다. 호출 전에 device.waitIdle()로
     * present까지 끝내야 한다 — fence만 기다리면 submit은 끝나도 present가 큐에 남아
     * swapchain을 붙잡고 있을 수 있다 (frame.md §6, §9).
     *
     * @param[in] extent 최신 창의 픽셀 크기. surface가 currentExtent를 채워 주면
     *                   (Win32) 무시되고, 미지정이면 (Wayland) 이 값을 min/max로
     *                   제한해 쓴다.
     *
     * @note 크기를 인자로 받는 이유는 Wayland처럼 surface가 창 크기를 알려 주지 않는
     *       경우가 있기 때문이다. 크기를 넘기지 않으면 호출자마다 창 크기와 swapchain
     *       크기가 어긋날 수 있다.
     */
    virtual void recreate(Extent2D extent) = 0;
};

} // namespace nxt::graphics::rhi
