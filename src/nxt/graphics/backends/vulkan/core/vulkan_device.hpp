#pragma once

#include <cstdint>
#include <memory>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/rhi/core/device.hpp>
#include <nxt/graphics/rhi/core/device_features.hpp>
#include <unordered_map>
#include <vector>

namespace nxt::graphics::vulkan {

/**
 * @brief rhi::Device의 Vulkan 구현이다.
 *
 * 물리 디바이스를 하나 골라 논리 디바이스를 만들고 역할별 queue를 얻는다.
 * 전용 compute/transfer family가 없으면 해당 역할은 그래픽스 큐로 폴백한다 (5-C1).
 *
 * @note rhi::Instance::createDevice()가 이 클래스를 만들어
 *       unique_ptr<rhi::Device>로 돌려준다. 직접 만들지 않는다.
 * @note Thread safety: thread-safe하지 않다.
 */
class VulkanDevice final : public rhi::Device {
public:
    /**
     * @brief surface에 present할 수 있는 물리 디바이스와 queue family를 골라
     *        논리 디바이스를 만든다.
     *
     * @param[in] instance 물리 디바이스를 열거할 인스턴스.
     * @param[in] surface present 지원 여부를 확인할 대상.
     * @return 만들어진 디바이스.
     */
    [[nodiscard]]
    static std::unique_ptr<VulkanDevice> create(vk::Instance instance, vk::SurfaceKHR surface);

    /// @brief 논리 디바이스를 파괴한다. queue는 디바이스와 함께 사라진다.
    ~VulkanDevice() override;

    VulkanDevice(const VulkanDevice&) = delete;
    VulkanDevice& operator=(const VulkanDevice&) = delete;

    /// @brief 커맨드 제출에 쓸 큐를 반환한다.
    [[nodiscard]]
    rhi::Queue graphicsQueue() const noexcept override;

    /// @brief present에 쓸 큐를 반환한다. 그래픽스 큐와 같은 큐일 수 있다.
    [[nodiscard]]
    rhi::Queue presentQueue() const noexcept override;

    /// @brief 역할에 해당하는 큐를 반환한다. 전용 큐가 없으면 그래픽스 큐이다.
    [[nodiscard]]
    rhi::Queue queue(rhi::QueueRole role) const noexcept override;

    /// @brief 역할에 해당하는 큐의 family·index·전용/폴백 여부를 반환한다.
    [[nodiscard]]
    rhi::QueueInfo queueInfo(rhi::QueueRole role) const noexcept override;

    /// @brief 시작 시 조회해 캐시한 선택 기능과 한계를 반환한다.
    [[nodiscard]]
    const rhi::DeviceFeatures& features() const noexcept override;

    /// @brief 역할에 해당하는 큐가 유휴 상태가 될 때까지 기다린다.
    void waitQueueIdle(rhi::QueueRole role) const override;

    /// @brief 제출된 모든 GPU 작업이 끝날 때까지 기다린다 (리사이즈·종료 경로).
    void waitIdle() const override;

    /// @brief backend 구현부가 vk::Device를 얻는 통로이다 (fence · semaphore · memory).
    [[nodiscard]]
    vk::Device device() const noexcept {
        return device_;
    }

    /// @brief backend 구현부가 vk::PhysicalDevice를 얻는 통로이다 (memory type 선택).
    [[nodiscard]]
    vk::PhysicalDevice physicalDevice() const noexcept {
        return physicalDevice_;
    }

    /// @brief 기본 그래픽스 command buffer pool을 반환한다.
    [[nodiscard]]
    vk::CommandPool commandPool() const noexcept {
        return commandPool_;
    }

    /// @brief 역할에 해당하는 command buffer pool을 반환한다.
    [[nodiscard]]
    vk::CommandPool commandPool(rhi::QueueRole role) const noexcept;

    /// @brief 여러 큐가 공유할 queue family 목록이다. buffer/image의 concurrent 공유에 쓴다.
    [[nodiscard]]
    const std::vector<std::uint32_t>& sharingQueueFamilies() const noexcept {
        return sharingQueueFamilies_;
    }

    /**
     * @brief 파이프라인 layout을 등록한다.
     *
     * rhi::createGraphicsPipeline()이 파이프라인을 만든 직후에 부른다.
     * push constant 명령은 layout이 필요한데 Vulkan API로는 파이프라인에서
     * layout을 되찾을 수 없어 여기서 기억한다.
     *
     * @param[in] pipeline rhi 파이프라인 핸들의 값.
     * @param[in] layout   그 파이프라인이 쓰는 layout.
     */
    void registerPipelineLayout(std::uint64_t pipeline, vk::PipelineLayout layout) const;

    /**
     * @brief 파이프라인에 묶인 layout을 반환한다.
     *
     * @param[in] pipeline rhi 파이프라인 핸들의 값.
     * @return 등록된 layout. 없으면 빈 핸들이다.
     */
    [[nodiscard]]
    vk::PipelineLayout pipelineLayout(std::uint64_t pipeline) const;

    /**
     * @brief layout을 목록에서 빼고 반환한다.
     *
     * 파이프라인을 파괴할 때 함께 호출한다. 등록되어 있지 않으면 빈 핸들이다.
     *
     * @param[in] pipeline rhi 파이프라인 핸들의 값.
     * @return 빼낸 layout.
     */
    [[nodiscard]]
    vk::PipelineLayout takePipelineLayout(std::uint64_t pipeline) const;

    /// @brief 이 디바이스가 쓴 그래픽스 queue family 인덱스이다 (timestamp 지원 조회).
    [[nodiscard]]
    std::uint32_t queueFamilyIndex() const noexcept {
        return features_.graphicsQueueFamily;
    }

private:
    /// @brief 역할별 큐 핸들이다. 전용 큐가 없으면 그래픽스 큐와 같은 핸들이다.
    struct Queues {
        vk::Queue graphics{};
        vk::Queue present{};
        vk::Queue compute{};
        vk::Queue transfer{};
    };

    /// @brief 생성자에 한 번 넘기는 디바이스 구성 요소이다.
    struct Init {
        vk::PhysicalDevice physicalDevice{};
        vk::Device device{};
        vk::CommandPool commandPool{};
        vk::CommandPool computeCommandPool{};
        vk::CommandPool transferCommandPool{};
        Queues queues{};
        std::vector<std::uint32_t> sharingQueueFamilies{};
        rhi::DeviceFeatures features{};
    };

    explicit VulkanDevice(Init init) noexcept;

    /// @brief memory type과 surface 지원 조회에 쓴다.
    vk::PhysicalDevice physicalDevice_{};

    /// @brief 이 디바이스가 만든 리소스(fence · semaphore · memory)의 소유자이다.
    vk::Device device_{};

    /// @brief 역할별 큐 핸들이다.
    Queues queues_{};

    /// @brief 이 디바이스가 만든 커맨드 버퍼의 소유자이다. 디바이스보다 먼저 파괴한다.
    vk::CommandPool commandPool_{};

    /// @brief 전용 compute family용 command pool이다. 전용 family가 없으면 빈 핸들이다.
    vk::CommandPool computeCommandPool_{};

    /// @brief 전용 transfer family용 command pool이다. 전용 family가 없으면 빈 핸들이다.
    vk::CommandPool transferCommandPool_{};

    /// @brief 여러 큐 family가 공유하는 family 목록이다.
    std::vector<std::uint32_t> sharingQueueFamilies_{};

    /// @brief 파이프라인별 pipeline layout이다.
    mutable std::unordered_map<std::uint64_t, vk::PipelineLayout> pipelineLayouts_;

    /// @brief 시작 시 조회한 선택 기능과 한계이다.
    rhi::DeviceFeatures features_{};
};

/**
 * @brief rhi::Device를 VulkanDevice로 되돌린다.
 *
 * A5의 자유 함수(memory · fence · semaphore)는 선언이 rhi/에 있고 정의가 이
 * 백엔드에 있다. 그래서 추상 Device에서 구체 타입을 되찾는 통로가 하나 필요하다.
 * 호출부마다 캐스트를 흩뿌리지 않으려고 여기 한 곳에 둔다.
 *
 * @note Release에서는 NXT_ASSERT가 사라져 static_cast만 남는다. dynamic_cast는
 *       Debug에서만 평가된다 — 컴파일 타임에 아는 사실을 매 호출 런타임에
 *       되찾지 않기 위해서다. 그래서 Release 비용은 0이다.
 *
 * @param[in] device 확인할 device.
 * @return 같은 객체를 VulkanDevice로 본 참조.
 */
[[nodiscard]]
const VulkanDevice& toVulkanDevice(const rhi::Device& device) noexcept;

} // namespace nxt::graphics::vulkan
