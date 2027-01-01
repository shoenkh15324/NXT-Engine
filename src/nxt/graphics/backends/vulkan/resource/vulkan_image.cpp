#include <cstdint>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/core/vulkan_device.hpp>
#include <nxt/graphics/rhi/resource/image.hpp>
#include <vector>

namespace nxt::graphics::vulkan {

namespace {

/**
 * @brief 형식에서 image view의 aspect mask를 고른다.
 *
 * 깊이 전용 형식은 depth, 깊이·스텐실 결합 형식은 둘 다, 그 밖의 형식은 color다.
 * 형식 전체를 나열하지 않고 default로 색을 고르는 이유는 색 형식이 계속 늘어나도
 * 이 함수가 바뀌지 않기 때문이다. 깊이 형식은 Vulkan이 정한 목록이 고정되어 있다.
 *
 * @param[in] format view를 만들 이미지의 형식.
 * @return 그 형식에 맞는 aspect mask.
 */
[[nodiscard]]
vk::ImageAspectFlags imageAspectMask(rhi::Format format) noexcept {
    switch (format) {
        case rhi::Format::D32SFloat:
            return vk::ImageAspectFlagBits::eDepth;
        case rhi::Format::D24UnormS8Uint:
        case rhi::Format::D32SFloatS8Uint:
            return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
        default:
            return vk::ImageAspectFlagBits::eColor;
    }
}

} // namespace

} // namespace nxt::graphics::vulkan

namespace nxt::graphics::rhi {

ImageAllocation createImage(const Device& device, const ImageDesc& desc) {
    NXT_ASSERT_MSG((desc.extent.width > 0) && (desc.extent.height > 0), "크기가 0인 이미지는 만들 수 없다.");
    NXT_ASSERT_MSG(desc.format != Format::Undefined, "형식이 정해지지 않은 이미지는 만들 수 없다.");
    NXT_ASSERT_MSG(static_cast<std::uint32_t>(desc.usage) != 0, "용도가 없는 이미지는 만들 수 없다.");
    NXT_ASSERT_MSG(desc.mipLevels > 0, "밉 단계가 0인 이미지는 만들 수 없다.");
    NXT_ASSERT_MSG(desc.arrayLayers > 0, "배열 레이어가 0인 이미지는 만들 수 없다.");
    NXT_ASSERT_MSG(!desc.cubemap || (desc.arrayLayers == 6), "큐브맵 이미지는 6개 레이어여야 한다.");
    NXT_ASSERT_MSG(!desc.cubemap || (desc.extent.width == desc.extent.height), "큐브맵 이미지는 정사각형이어야 한다.");
    NXT_ASSERT_MSG(desc.depth > 0, "깊이가 0인 이미지는 만들 수 없다.");
    NXT_ASSERT_MSG(desc.volume || (desc.depth == 1), "2D 이미지의 깊이는 1이어야 한다.");
    NXT_ASSERT_MSG(!desc.volume || (desc.arrayLayers == 1), "3D 볼륨 이미지는 배열 레이어가 1이어야 한다.");
    NXT_ASSERT_MSG(!(desc.volume && desc.cubemap), "3D 볼륨 이미지는 큐브맵일 수 없다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);
    const vk::Device vkDevice = vulkan::toVulkanDevice(device).device();
    const std::vector<std::uint32_t>& sharingFamilies = vulkanDevice.sharingQueueFamilies();

    vk::ImageCreateInfo createInfo{};
    createInfo.imageType = desc.volume ? vk::ImageType::e3D : vk::ImageType::e2D;
    createInfo.format = vulkan::toVulkan(desc.format);
    createInfo.extent = vk::Extent3D{desc.extent.width, desc.extent.height, desc.volume ? desc.depth : 1u};
    createInfo.mipLevels = desc.mipLevels;
    createInfo.arrayLayers = desc.arrayLayers;
    createInfo.samples = vk::SampleCountFlagBits::e1;
    createInfo.tiling = vk::ImageTiling::eOptimal;
    createInfo.usage = vulkan::toVulkan(desc.usage);
    if (desc.cubemap) {
        createInfo.flags |= vk::ImageCreateFlagBits::eCubeCompatible;
    }
    // 5-C2: 업로드 큐가 쓴 이미지를 그래픽스가 샘플링하므로 전용 family가 있으면
    // concurrent sharing으로 생성한다.
    if (sharingFamilies.size() > 1) {
        createInfo.sharingMode = vk::SharingMode::eConcurrent;
        createInfo.queueFamilyIndexCount = static_cast<std::uint32_t>(sharingFamilies.size());
        createInfo.pQueueFamilyIndices = sharingFamilies.data();
    } else {
        createInfo.sharingMode = vk::SharingMode::eExclusive;
    }
    createInfo.initialLayout = vk::ImageLayout::eUndefined;

    const auto created = vkDevice.createImage(createInfo);
    VK_CHECK(created.result);

    // 정렬 때문에 요구 크기가 픽셀 크기에서 계산한 값보다 클 수 있다. 할당은
    // requirements.size로 하고, memory type도 이 이미지가 쓸 수 있는 비트 안에서만 고른다.
    const vk::MemoryRequirements requirements = vkDevice.getImageMemoryRequirements(created.value);
    const Memory memory = allocateMemory(device, requirements.size, desc.memoryProperty, requirements.memoryTypeBits);

    const vk::DeviceMemory vkMemory = vulkan::toVkHandle<vk::DeviceMemory>(memory);
    VK_CHECK(vkDevice.bindImageMemory(created.value, vkMemory, 0));

    const ImageAllocation allocation{vulkan::fromVkHandle<ImageTag>(created.value), memory};
    NXT_LOG_DEBUG(Graphics, Vulkan,
                  "image created: image={:#x} memory={:#x} extent={}x{} mips={} format={} allocated={}",
                  allocation.image.value(), memory.value(), desc.extent.width, desc.extent.height, desc.mipLevels,
                  vk::to_string(createInfo.format), requirements.size);
    return allocation;
}

void destroyImage(const Device& device, const ImageAllocation& allocation) {
    NXT_ASSERT_MSG(allocation.image.valid(), "유효하지 않은 image를 해제하려 했다.");
    NXT_ASSERT_MSG(allocation.memory.valid(), "유효하지 않은 memory를 해제하려 했다.");

    const vk::Device vkDevice = vulkan::toVulkanDevice(device).device();

    // 메모리를 먼저 해제하면 이미지가 죽은 메모리를 가리킨다. 이미지가 먼저다.
    // 이 이미지에 만든 view가 남아 있으면 Vulkan이 파괴를 거부하므로 호출자가 먼저 지운다.
    const vk::Image vkImage = vulkan::toVkHandle<vk::Image>(allocation.image);
    vkDevice.destroyImage(vkImage);
    NXT_LOG_DEBUG(Graphics, Vulkan, "image destroyed: image={:#x}", allocation.image.value());

    freeMemory(device, allocation.memory);
}

ImageView createImageView(const Device& device, const ImageViewDesc& desc) {
    NXT_ASSERT_MSG(desc.image.valid(), "유효하지 않은 image로 image view를 만들려 했다.");
    NXT_ASSERT_MSG(desc.format != Format::Undefined, "형식이 정해지지 않은 image view는 만들 수 없다.");
    NXT_ASSERT_MSG(desc.mipLevelCount > 0, "밉 범위가 0인 image view는 만들 수 없다.");
    NXT_ASSERT_MSG(desc.arrayLayerCount > 0, "레이어 범위가 0인 image view는 만들 수 없다.");
    NXT_ASSERT_MSG(!desc.cubemap || (desc.arrayLayerCount == 6), "큐브맵 view는 6개 레이어여야 한다.");
    NXT_ASSERT_MSG(!(desc.cubemap && desc.volume), "큐브맵 view는 3D 볼륨 view일 수 없다.");
    NXT_ASSERT_MSG(!desc.volume || (desc.arrayLayerCount == 1), "3D 볼륨 view는 레이어가 1이어야 한다.");

    vk::ImageViewCreateInfo createInfo{};
    createInfo.image = vulkan::toVkHandle<vk::Image>(desc.image);
    createInfo.viewType =
        desc.cubemap ? vk::ImageViewType::eCube : (desc.volume ? vk::ImageViewType::e3D : vk::ImageViewType::e2D);
    createInfo.format = vulkan::toVulkan(desc.format);
    // aspect가 Color(기본값)이면 형식에서 유도하고, Depth/Stencil이면 지정한 값을 쓴다.
    if (desc.aspect == rhi::ImageAspect::Color) {
        createInfo.subresourceRange.aspectMask = vulkan::imageAspectMask(desc.format);
    } else if (desc.aspect == rhi::ImageAspect::Depth) {
        createInfo.subresourceRange.aspectMask = vk::ImageAspectFlagBits::eDepth;
    } else {
        createInfo.subresourceRange.aspectMask = vk::ImageAspectFlagBits::eStencil;
    }
    createInfo.subresourceRange.baseMipLevel = desc.baseMipLevel;
    createInfo.subresourceRange.levelCount = desc.mipLevelCount;
    createInfo.subresourceRange.baseArrayLayer = desc.baseArrayLayer;
    createInfo.subresourceRange.layerCount = desc.arrayLayerCount;

    const auto created = vulkan::toVulkanDevice(device).device().createImageView(createInfo);
    VK_CHECK(created.result);

    const ImageView view = vulkan::fromVkHandle<ImageViewTag>(created.value);
    NXT_LOG_DEBUG(Graphics, Vulkan, "image view created: view={:#x} image={:#x} mip={} count={} format={}",
                  view.value(), desc.image.value(), desc.baseMipLevel, desc.mipLevelCount,
                  vk::to_string(createInfo.format));
    return view;
}

void destroyImageView(const Device& device, const ImageView& view) {
    NXT_ASSERT_MSG(view.valid(), "유효하지 않은 image view를 해제하려 했다.");

    const vk::ImageView vkView = vulkan::toVkHandle<vk::ImageView>(view);
    vulkan::toVulkanDevice(device).device().destroyImageView(vkView);
    NXT_LOG_DEBUG(Graphics, Vulkan, "image view destroyed: view={:#x}", view.value());
}

bool supportsLinearBlit(const Device& device, Format format) {
    if (format == Format::Undefined) {
        return false;
    }

    const vk::FormatProperties properties =
        vulkan::toVulkanDevice(device).physicalDevice().getFormatProperties(vulkan::toVulkan(format));
    const vk::FormatFeatureFlags required = vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eBlitDst |
                                            vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
    return (properties.optimalTilingFeatures & required) == required;
}

} // namespace nxt::graphics::rhi
