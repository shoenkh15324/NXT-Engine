#include <algorithm>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/core/vulkan_device.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nxt::graphics::vulkan {

namespace {

/// @brief 고른 물리 디바이스와 그 안의 queue family이다.
struct DeviceSelection {
    vk::PhysicalDevice physicalDevice;
    std::uint32_t queueFamily;
};

/**
 * @brief 물리 디바이스 종류별 선택 우선순위다. 값이 클수록 먼저 고른다.
 *
 * 내장 GPU와 외장 GPU가 함께 보이는 노트북·데스크톱에서 가능하면 외장 GPU를
 * 쓰기 위한 규칙이다. 조건을 만족하는 디바이스가 여럿이면 종류 순으로 고르고,
 * 같은 종류끼리는 열거 순서를 따른다.
 *
 * @param[in] type Vulkan이 보고한 물리 디바이스 종류.
 * @return 선택 우선순위.
 */
[[nodiscard]]
int deviceTypePriority(vk::PhysicalDeviceType type) noexcept {
    switch (type) {
        case vk::PhysicalDeviceType::eDiscreteGpu:
            return 4;
        case vk::PhysicalDeviceType::eIntegratedGpu:
            return 3;
        case vk::PhysicalDeviceType::eVirtualGpu:
            return 2;
        case vk::PhysicalDeviceType::eCpu:
            return 1;
        case vk::PhysicalDeviceType::eOther:
        default:
            return 0;
    }
}

/**
 * @brief surface에 present할 수 있는 그래픽스 queue family를 가진 물리 디바이스 중
 *        우선순위가 가장 높은 것을 고른다.
 *
 * 조건은 두 가지다 — 그 family에 그래픽스 큐가 있고(queueFlags), 그 큐가 이 surface에
 * present할 수 있다(getSurfaceSupportKHR). 둘 중 하나만 보면 논리 디바이스 생성이나
 * 나중의 present에서 실패한다. 물리 디바이스 선택이 Surface에 달려 있는 이유다
 * (rhi.md §8).
 *
 * 조건을 만족하는 디바이스가 여럿이면 외장 GPU(DiscreteGpu)를 내장 GPU보다 먼저
 * 고른다. llvmpipe 같은 CPU 구현은 하드웨어 GPU가 없을 때만 쓴다.
 *
 * @param[in] instance 물리 디바이스를 열거할 인스턴스.
 * @param[in] surface  present 지원 여부를 확인할 surface.
 * @return 고른 디바이스와 queue family. 조건을 만족하는 것이 없으면 종료한다.
 */
[[nodiscard]]
DeviceSelection selectDevice(vk::Instance instance, vk::SurfaceKHR surface) {
    const auto enumerated = instance.enumeratePhysicalDevices();
    VK_CHECK(enumerated.result);
    const std::vector<vk::PhysicalDevice>& devices = enumerated.value;

    if (devices.empty()) {
        ::nxt::core::diag::reportAssertFailure(
            {"physical devices", "Vulkan을 지원하는 GPU가 없다.", __FILE__, __func__, __LINE__});
    }

    DeviceSelection selected{};
    vk::PhysicalDeviceProperties selectedProperties{};
    int selectedPriority = -1;
    bool found = false;

    for (const vk::PhysicalDevice device : devices) {
        const std::vector<vk::QueueFamilyProperties> families = device.getQueueFamilyProperties();

        for (std::uint32_t index = 0; index < families.size(); ++index) {
            if (!(families[index].queueFlags & vk::QueueFlagBits::eGraphics)) {
                continue;
            }

            // Vulkan-Hpp의 enhanced 호출(getSurfaceSupportKHR)은 실패 결과를 assert로
            // 끝낸다. WSL의 dzn처럼 conformant가 아닌 드라이버는 이 질의 자체를 오류로
            // 돌려주므로, 원시 호출로 결과를 받아 "이 디바이스로는 present할 수 없다"로
            // 처리하고 다음 후보로 넘어간다. 비 conformant 드라이버 하나 때문에 정상
            // 디바이스까지 못 쓰게 되면 안 된다.
            vk::Bool32 supported = VK_FALSE;
            const VkResult supportResult =
                VULKAN_HPP_DEFAULT_DISPATCHER.vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface, &supported);
            if (supportResult != VK_SUCCESS) {
                NXT_LOG_WARN(Graphics, Vulkan, "surface support query failed ({}); skipping device",
                             vk::to_string(static_cast<vk::Result>(supportResult)));
                continue;
            }
            if (supported == VK_FALSE) {
                continue;
            }

            const vk::PhysicalDeviceProperties properties = device.getProperties();
            const int priority = deviceTypePriority(properties.deviceType);
            NXT_LOG_DEBUG(Graphics, Vulkan, "physical device candidate: {} ({}) family={} priority={}",
                          std::string_view(properties.deviceName), vk::to_string(properties.deviceType), index,
                          priority);

            if (!found || priority > selectedPriority) {
                selected = {device, index};
                selectedProperties = properties;
                selectedPriority = priority;
                found = true;
            }
            break;
        }
    }

    if (!found) {
        ::nxt::core::diag::reportAssertFailure(
            {"queue family", "graphics와 present를 함께 지원하는 queue family가 없다.", __FILE__, __func__, __LINE__});
    }

    // 무엇을 골랐는지 남긴다. 다중 GPU 환경에서 "왜 이 GPU인가"를 추적할 수 있어야 한다.
    NXT_LOG_INFO(Graphics, Vulkan, "physical device selected: {} ({}) family={}",
                 std::string_view(selectedProperties.deviceName), vk::to_string(selectedProperties.deviceType),
                 selected.queueFamily);
    return selected;
}

/**
 * @brief 물리 디바이스가 디바이스 확장을 지원하는지 확인한다.
 *
 * 인스턴스 확장(VK_KHR_surface)과 디바이스 확장(VK_KHR_swapchain)은 다른 목록이다.
 * 지원하지 않는 확장을 켜면 vkCreateDevice가 VK_ERROR_EXTENSION_NOT_PRESENT로
 * 실패하는데, 그 시점에는 어느 확장이 문제인지 알 수 없다. 그래서 먼저 확인해
 * 이름을 남긴다 — GPU 오류는 복구 불가능하므로 로그가 유일한 단서다 (rhi.md §7).
 *
 * @param[in] physicalDevice 확인할 디바이스.
 * @param[in] name           필요한 확장 이름.
 */
void requireDeviceExtension(vk::PhysicalDevice physicalDevice, const char* name) {
    const auto enumerated = physicalDevice.enumerateDeviceExtensionProperties();
    VK_CHECK(enumerated.result);

    for (const vk::ExtensionProperties& extension : enumerated.value) {
        if (std::strcmp(extension.extensionName.data(), name) == 0) {
            return;
        }
    }

    NXT_LOG_ERROR(Graphics, Vulkan, "device extension not supported: {}", std::string_view{name});
    ::nxt::core::diag::reportAssertFailure(
        {"device extension", "필요한 device 확장을 지원하지 않는 GPU이다.", __FILE__, __func__, __LINE__});
}

/**
 * @brief 물리 디바이스에서 선택 기능·한계·queue family를 조회한다 (5-A0).
 *
 * descriptorIndexing은 Vulkan 1.2 기능 구조체에서 읽는다. 물리 디바이스가
 * 1.2 미만이면 descriptorIndexing은 미지원으로 둔다. drawIndirect는 Vulkan
 * 1.0부터 필수 core 기능이라 모든 디바이스에서 지원으로 판정한다.
 *
 * @param[in] physicalDevice 조회할 물리 디바이스.
 * @param[in] queueFamily    디바이스 생성에 쓴 그래픽스 queue family 인덱스.
 * @return 조회한 기능 판정. 호출자가 캐시한다.
 */
[[nodiscard]]
rhi::DeviceFeatures queryDeviceFeatures(vk::PhysicalDevice physicalDevice, std::uint32_t queueFamily) {
    rhi::DeviceFeatures features{};

    const vk::PhysicalDeviceProperties properties = physicalDevice.getProperties();
    features.deviceName = std::string(std::string_view(properties.deviceName));
    features.apiVersion = properties.apiVersion;

    // drawIndirect는 Vulkan 1.0 core 명령이라 기능 비트가 없다. 디바이스를
    // 만들 수 있는 Vulkan 환경이면 항상 지원한다.
    features.drawIndirect = true;

    const std::uint32_t major = (properties.apiVersion >> 22u) & 0x7Fu;
    const std::uint32_t minor = (properties.apiVersion >> 12u) & 0x3FFu;
    if ((major > 1u) || ((major == 1u) && (minor >= 1u))) {
        vk::PhysicalDeviceVulkan11Features vulkan11{};
        vk::PhysicalDeviceFeatures2 features2{};
        features2.pNext = &vulkan11;
        physicalDevice.getFeatures2(&features2);
        features.shaderDrawParameters = (vulkan11.shaderDrawParameters == VK_TRUE);
    }
    if ((major > 1u) || ((major == 1u) && (minor >= 2u))) {
        vk::PhysicalDeviceVulkan12Features vulkan12{};
        vk::PhysicalDeviceFeatures2 features2{};
        features2.pNext = &vulkan12;
        physicalDevice.getFeatures2(&features2);
        features.descriptorIndexing = (vulkan12.descriptorIndexing == VK_TRUE);
        features.drawIndirectCount = (vulkan12.drawIndirectCount == VK_TRUE);
    }

    const vk::PhysicalDeviceLimits& limits = properties.limits;
    features.maxPerStageDescriptorSamplers = limits.maxPerStageDescriptorSamplers;
    features.maxPerStageDescriptorSampledImages = limits.maxPerStageDescriptorSampledImages;
    features.maxPerStageDescriptorUniformBuffers = limits.maxPerStageDescriptorUniformBuffers;
    features.maxPerStageDescriptorStorageBuffers = limits.maxPerStageDescriptorStorageBuffers;
    features.maxPerStageDescriptorStorageImages = limits.maxPerStageDescriptorStorageImages;

    const std::vector<vk::QueueFamilyProperties> families = physicalDevice.getQueueFamilyProperties();
    NXT_ASSERT_MSG(queueFamily < families.size(), "queue family 인덱스가 목록 범위를 벗어났다.");
    features.graphicsQueueFamily = queueFamily;

    for (std::uint32_t index = 0; index < families.size(); ++index) {
        const vk::QueueFamilyProperties& family = families[index];
        const bool graphics = static_cast<bool>(family.queueFlags & vk::QueueFlagBits::eGraphics);
        const bool compute = static_cast<bool>(family.queueFlags & vk::QueueFlagBits::eCompute);
        const bool transfer = static_cast<bool>(family.queueFlags & vk::QueueFlagBits::eTransfer);

        if ((index == queueFamily) && (family.timestampValidBits != 0)) {
            features.timestamp = true;
        }
        if (compute && !graphics && (features.dedicatedComputeQueueFamily == rhi::kInvalidQueueFamily)) {
            features.dedicatedComputeQueueFamily = index;
        }
        if (transfer && !graphics && !compute && (features.dedicatedTransferQueueFamily == rhi::kInvalidQueueFamily)) {
            features.dedicatedTransferQueueFamily = index;
        }
    }

    return features;
}

} // namespace

std::unique_ptr<VulkanDevice> VulkanDevice::create(vk::Instance instance, vk::SurfaceKHR surface) {
    const DeviceSelection selection = selectDevice(instance, surface);

    // VK_KHR_swapchain은 디바이스 확장이다. A5에서 swapchain을 만들기 시작하므로
    // 여기서 켠다 (rhi.md §8). 확장이 없으면 vkCreateDevice가 실패하는데 그때는
    // 원인을 알 수 없으므로 먼저 지원 여부를 확인한다.
    requireDeviceExtension(selection.physicalDevice, vk::KHRSwapchainExtensionName);

    const char* const enabledExtensions[] = {vk::KHRSwapchainExtensionName};

    // 5-C1: 전용 compute/transfer queue family를 queue create info에 넣으려면
    // 디바이스 생성 전에 기능을 조회해야 한다.
    rhi::DeviceFeatures features = queryDeviceFeatures(selection.physicalDevice, selection.queueFamily);

    const float priority = 1.0f;
    std::vector<vk::DeviceQueueCreateInfo> queueInfos;
    queueInfos.reserve(3);

    const auto addQueueFamily = [&](std::uint32_t family) {
        vk::DeviceQueueCreateInfo queueInfo{};
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        queueInfos.push_back(queueInfo);
    };

    addQueueFamily(selection.queueFamily);
    if (features.hasDedicatedComputeQueue()) {
        addQueueFamily(features.dedicatedComputeQueueFamily);
    }
    if (features.hasDedicatedTransferQueue()) {
        addQueueFamily(features.dedicatedTransferQueueFamily);
    }

    // 5-A2: 고정 크기 sampler2D 배열을 push constant 인덱스로 동적 샘플링한다.
    // 이 기능은 Vulkan 1.0 선택 기능이라 디바이스 생성 시 명시적으로 켜야 한다.
    const vk::PhysicalDeviceFeatures supportedFeatures = selection.physicalDevice.getFeatures();
    NXT_ASSERT_MSG(supportedFeatures.shaderSampledImageArrayDynamicIndexing == VK_TRUE,
                   "shaderSampledImageArrayDynamicIndexing 기능이 없는 GPU에서는 base color 텍스처 배열을 쓸 수 없다.");
    vk::PhysicalDeviceFeatures enabledFeatures{};
    enabledFeatures.shaderSampledImageArrayDynamicIndexing = VK_TRUE;

    vk::PhysicalDeviceVulkan11Features vulkan11Features{};
    vulkan11Features.shaderDrawParameters = (features.shaderDrawParameters ? VK_TRUE : VK_FALSE);
    vk::PhysicalDeviceVulkan12Features vulkan12Features{};
    vulkan12Features.drawIndirectCount = (features.drawIndirectCount ? VK_TRUE : VK_FALSE);

    vk::DeviceCreateInfo createInfo{};
    createInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueInfos.size());
    createInfo.pQueueCreateInfos = queueInfos.data();
    createInfo.enabledExtensionCount = 1;
    createInfo.ppEnabledExtensionNames = enabledExtensions;
    createInfo.pEnabledFeatures = &enabledFeatures;
    void* featureChain = nullptr;
    if (features.drawIndirectCount) {
        featureChain = &vulkan12Features;
    }
    if (features.shaderDrawParameters) {
        vulkan11Features.pNext = featureChain;
        featureChain = &vulkan11Features;
    }
    createInfo.pNext = featureChain;

    const auto created = selection.physicalDevice.createDevice(createInfo);
    VK_CHECK(created.result);
    const vk::Device device = created.value;

    // 5-C1: 역할별 큐를 얻는다. 전용 family가 없으면 그래픽스 큐로 폴백한다.
    const vk::Queue graphicsQueue = device.getQueue(selection.queueFamily, 0);
    const Queues queues{
        .graphics = graphicsQueue,
        .present = graphicsQueue,
        .compute = features.hasDedicatedComputeQueue() ? device.getQueue(features.dedicatedComputeQueueFamily, 0)
                                                       : graphicsQueue,
        .transfer = features.hasDedicatedTransferQueue() ? device.getQueue(features.dedicatedTransferQueueFamily, 0)
                                                         : graphicsQueue,
    };

    // 5-C2: 역할별 family에 맞는 command pool을 만든다. 전용 family가 없는 역할은
    // 그래픽스 pool을 그대로 쓴다.
    const auto createCommandPoolForFamily = [&device](std::uint32_t family) {
        vk::CommandPoolCreateInfo poolInfo{};
        poolInfo.flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer;
        poolInfo.queueFamilyIndex = family;

        const auto pool = device.createCommandPool(poolInfo);
        VK_CHECK(pool.result);
        return pool.value;
    };

    const vk::CommandPool graphicsPool = createCommandPoolForFamily(selection.queueFamily);
    const vk::CommandPool computePool = features.hasDedicatedComputeQueue()
                                            ? createCommandPoolForFamily(features.dedicatedComputeQueueFamily)
                                            : vk::CommandPool{};
    const vk::CommandPool transferPool = features.hasDedicatedTransferQueue()
                                             ? createCommandPoolForFamily(features.dedicatedTransferQueueFamily)
                                             : vk::CommandPool{};

    // 5-C2: 업로드 큐가 다른 family에서 작성한 buffer/image를 그래픽스가 읽으려면
    // ownership transfer 또는 concurrent sharing이 필요하다. RHI는 모든 버퍼·이미지를
    // 공유 family 목록으로 concurrent 생성해 검증 오류 없이 큐 간 접근을 허용한다.
    std::vector<std::uint32_t> sharingFamilies;
    sharingFamilies.push_back(selection.queueFamily);
    const auto addSharingFamily = [&sharingFamilies](std::uint32_t family) {
        if (std::find(sharingFamilies.begin(), sharingFamilies.end(), family) == sharingFamilies.end()) {
            sharingFamilies.push_back(family);
        }
    };
    if (features.hasDedicatedComputeQueue()) {
        addSharingFamily(features.dedicatedComputeQueueFamily);
    }
    if (features.hasDedicatedTransferQueue()) {
        addSharingFamily(features.dedicatedTransferQueueFamily);
    }

    // make_unique는 private 생성자를 못 부른다. 여기서만 new를 쓴다.
    return std::unique_ptr<VulkanDevice>(new VulkanDevice(Init{
        .physicalDevice = selection.physicalDevice,
        .device = device,
        .commandPool = graphicsPool,
        .computeCommandPool = computePool,
        .transferCommandPool = transferPool,
        .queues = queues,
        .sharingQueueFamilies = std::move(sharingFamilies),
        .features = std::move(features),
    }));
}

VulkanDevice::VulkanDevice(Init init) noexcept
    : physicalDevice_{init.physicalDevice},
      device_{init.device},
      queues_{init.queues},
      commandPool_{init.commandPool},
      computeCommandPool_{init.computeCommandPool},
      transferCommandPool_{init.transferCommandPool},
      sharingQueueFamilies_{std::move(init.sharingQueueFamilies)},
      features_{std::move(init.features)} {}

VulkanDevice::~VulkanDevice() {
    // 파이프라인이 정상적으로 파괴되면 목록은 비어 있다. 남아 있으면 여기서
    // 정리해 디바이스보다 오래 사는 layout이 없게 한다.
    for (const auto& entry : pipelineLayouts_) {
        device_.destroyPipelineLayout(entry.second);
    }
    pipelineLayouts_.clear();

    // queue는 디바이스가 소유하므로 함께 사라진다. pool은 디바이스보다 먼저 파괴한다.
    if (features_.hasDedicatedTransferQueue()) {
        device_.destroyCommandPool(transferCommandPool_);
    }
    if (features_.hasDedicatedComputeQueue()) {
        device_.destroyCommandPool(computeCommandPool_);
    }
    device_.destroyCommandPool(commandPool_);
    device_.destroy();
}

rhi::Queue VulkanDevice::graphicsQueue() const noexcept {
    return fromVkHandle<rhi::QueueTag>(queues_.graphics);
}

rhi::Queue VulkanDevice::presentQueue() const noexcept {
    return fromVkHandle<rhi::QueueTag>(queues_.present);
}

rhi::Queue VulkanDevice::queue(rhi::QueueRole role) const noexcept {
    switch (role) {
        case rhi::QueueRole::Compute:
            return fromVkHandle<rhi::QueueTag>(queues_.compute);
        case rhi::QueueRole::Transfer:
            return fromVkHandle<rhi::QueueTag>(queues_.transfer);
        case rhi::QueueRole::Graphics:
        default:
            return fromVkHandle<rhi::QueueTag>(queues_.graphics);
    }
}

vk::CommandPool VulkanDevice::commandPool(rhi::QueueRole role) const noexcept {
    switch (role) {
        case rhi::QueueRole::Compute:
            if (features_.hasDedicatedComputeQueue()) {
                return computeCommandPool_;
            }
            break;
        case rhi::QueueRole::Transfer:
            if (features_.hasDedicatedTransferQueue()) {
                return transferCommandPool_;
            }
            break;
        case rhi::QueueRole::Graphics:
        default:
            break;
    }
    return commandPool_;
}

rhi::QueueInfo VulkanDevice::queueInfo(rhi::QueueRole role) const noexcept {
    switch (role) {
        case rhi::QueueRole::Compute:
            if (features_.hasDedicatedComputeQueue()) {
                return rhi::QueueInfo{
                    .family = features_.dedicatedComputeQueueFamily,
                    .index = 0,
                    .dedicated = true,
                    .fallback = false,
                };
            }
            break;
        case rhi::QueueRole::Transfer:
            if (features_.hasDedicatedTransferQueue()) {
                return rhi::QueueInfo{
                    .family = features_.dedicatedTransferQueueFamily,
                    .index = 0,
                    .dedicated = true,
                    .fallback = false,
                };
            }
            break;
        case rhi::QueueRole::Graphics:
        default:
            break;
    }

    return rhi::QueueInfo{
        .family = features_.graphicsQueueFamily,
        .index = 0,
        .dedicated = false,
        .fallback = (role != rhi::QueueRole::Graphics),
    };
}

void VulkanDevice::waitQueueIdle(rhi::QueueRole role) const {
    if ((role == rhi::QueueRole::Compute) && features_.hasDedicatedComputeQueue()) {
        VK_CHECK(queues_.compute.waitIdle());
        return;
    }
    if ((role == rhi::QueueRole::Transfer) && features_.hasDedicatedTransferQueue()) {
        VK_CHECK(queues_.transfer.waitIdle());
        return;
    }
    VK_CHECK(queues_.graphics.waitIdle());
}

const rhi::DeviceFeatures& VulkanDevice::features() const noexcept {
    return features_;
}

void VulkanDevice::waitIdle() const {
    // fence는 submit 완료만 알려 준다. present는 큐 연산이라 여기서 함께 기다린다.
    // VULKAN_HPP_NO_EXCEPTIONS에서는 vk::Device::waitIdle()이 Result를 그대로
    // 돌려주므로 VK_CHECK에 바로 넘길 수 있다.
    VK_CHECK(device_.waitIdle());
}

void VulkanDevice::registerPipelineLayout(std::uint64_t pipeline, vk::PipelineLayout layout) const {
    const bool inserted = pipelineLayouts_.emplace(pipeline, layout).second;
    NXT_ASSERT_MSG(inserted, "이미 layout이 등록된 pipeline이다.");
    (void)inserted;
}

vk::PipelineLayout VulkanDevice::pipelineLayout(std::uint64_t pipeline) const {
    const auto found = pipelineLayouts_.find(pipeline);
    NXT_ASSERT_MSG(found != pipelineLayouts_.end(), "등록되지 않은 pipeline의 layout을 요청했다.");
    return (found != pipelineLayouts_.end()) ? found->second : vk::PipelineLayout{};
}

vk::PipelineLayout VulkanDevice::takePipelineLayout(std::uint64_t pipeline) const {
    const auto found = pipelineLayouts_.find(pipeline);
    if (found == pipelineLayouts_.end()) {
        return vk::PipelineLayout{};
    }

    const vk::PipelineLayout layout = found->second;
    pipelineLayouts_.erase(found);
    return layout;
}

const VulkanDevice& toVulkanDevice(const rhi::Device& device) noexcept {
    NXT_ASSERT_MSG(dynamic_cast<const VulkanDevice*>(&device) != nullptr, "Vulkan 백엔드가 아닌 Device를 넘겼다.");
    return static_cast<const VulkanDevice&>(device);
}

} // namespace nxt::graphics::vulkan
