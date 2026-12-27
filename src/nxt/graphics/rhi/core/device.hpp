#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/common/handle.hpp>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <nxt/graphics/rhi/core/instance.hpp>

namespace nxt::graphics::rhi {

/// @brief Queue를 다른 종류의 리소스와 구분하기 위한 빈 태그이다.
struct QueueTag {};

/**
 * @brief GPU 작업을 제출하고 화면에 제시하는 통로이다.
 *
 * @note 값 핸들이다. Vulkan에서 VkQueue는 디스패치 가능한 핸들(포인터)이라
 *       ResourceHandle로 옮길 때 reinterpret_cast가 필요하다.
 * @note 5-C1부터 역할별 큐를 노출하지만, 전용 큐가 없으면 그래픽스 큐로
 *       폴백하는 단일 큐 경로가 그대로 동작한다.
 */
using Queue = ResourceHandle<QueueTag>;

/// @brief 큐가 맡는 GPU 작업 종류이다.
enum class QueueRole : std::uint8_t {
    Graphics, ///< 그래픽스·present 큐이다.
    Compute,  ///< compute 제출용 큐이다. 전용 family가 없으면 그래픽스 큐로 폴백한다.
    Transfer, ///< transfer 제출용 큐이다. 전용 family가 없으면 그래픽스 큐로 폴백한다.
};

/**
 * @brief 역할에 해당하는 큐의 family·index와 전용/폴백 여부이다.
 *
 * @note Vulkan에서는 family마다 큐를 1개만 만들므로 index는 항상 0이다.
 */
struct QueueInfo {
    /// @brief 실제로 선택된 queue family 인덱스이다.
    std::uint32_t family{kInvalidQueueFamily};

    /// @brief 그 family 안의 queue index이다. 현재 항상 0이다.
    std::uint32_t index{0};

    /// @brief 그래픽스와 다른 전용 family를 쓰는지 여부이다.
    bool dedicated{false};

    /// @brief 요청한 역할이 그래픽스 큐로 폴백했는지 여부이다.
    bool fallback{false};
};

/**
 * @brief Device를 만드는 데 필요한 설정이다.
 */
struct DeviceDesc {
    /// @brief 그릴 대상 창이다. 유효한 Surface여야 한다.
    Surface surface;
};

/**
 * @brief GPU 작업을 실제로 수행하는 객체이다.
 *
 * @note 생성은 Instance::createDevice()가 하고, 파괴는 소멸자가 맡는다.
 * @note Thread safety: thread-safe하지 않다. 생성과 파괴는 같은 스레드에서 한다.
 */
class Device {
public:
    virtual ~Device() = default;

    /**
     * @brief 커맨드 버퍼를 제출할 그래픽스 큐를 반환한다.
     */
    [[nodiscard]]
    virtual Queue graphicsQueue() const noexcept = 0;

    /**
     * @brief 완성된 이미지를 화면에 제시할 큐를 반환한다.
     */
    [[nodiscard]]
    virtual Queue presentQueue() const noexcept = 0;

    /**
     * @brief 역할에 해당하는 큐를 반환한다.
     *
     * 기본 구현은 단일 큐 폴백으로 항상 그래픽스 큐를 반환한다.
     */
    [[nodiscard]]
    virtual Queue queue(QueueRole role) const noexcept {
        (void)role;
        return graphicsQueue();
    }

    /// @brief compute 제출용 큐를 반환한다. 전용 큐가 없으면 그래픽스 큐이다.
    [[nodiscard]]
    Queue computeQueue() const noexcept {
        return queue(QueueRole::Compute);
    }

    /// @brief transfer 제출용 큐를 반환한다. 전용 큐가 없으면 그래픽스 큐이다.
    [[nodiscard]]
    Queue transferQueue() const noexcept {
        return queue(QueueRole::Transfer);
    }

    /**
     * @brief 역할에 해당하는 큐의 family·index·폴백 여부를 반환한다.
     *
     * 기본 구현은 단일 그래픽스 큐 계약을 나타낸다.
     */
    [[nodiscard]]
    virtual QueueInfo queueInfo(QueueRole role) const noexcept {
        return QueueInfo{
            .family = features().graphicsQueueFamily,
            .index = 0,
            .dedicated = false,
            .fallback = (role != QueueRole::Graphics),
        };
    }

    /**
     * @brief 디바이스 생성 시 조회한 선택 기능과 한계를 반환한다.
     */
    [[nodiscard]]
    virtual const DeviceFeatures& features() const noexcept = 0;

    /**
     * @brief 역할에 해당하는 큐가 유휴 상태가 될 때까지 기다린다.
     *
     * 기본 구현은 전체 Device 대기로 폴백한다.
     */
    virtual void waitQueueIdle(QueueRole role) const {
        (void)role;
        waitIdle();
    }

    /**
     * @brief 제출된 모든 GPU 작업이 끝날 때까지 기다린다.
     */
    virtual void waitIdle() const = 0;
};

} // namespace nxt::graphics::rhi
