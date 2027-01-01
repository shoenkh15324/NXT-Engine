#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/core/vulkan_device.hpp>
#include <nxt/graphics/rhi/resource/sampler.hpp>

namespace nxt::graphics::rhi {

Sampler createSampler(const Device& device, const SamplerDesc& desc) {
    vk::SamplerCreateInfo createInfo{};
    createInfo.magFilter = vulkan::toVulkan(desc.magFilter);
    createInfo.minFilter = vulkan::toVulkan(desc.minFilter);
    createInfo.mipmapMode = vulkan::toVulkan(desc.mipmapMode);
    createInfo.addressModeU = vulkan::toVulkan(desc.addressU);
    createInfo.addressModeV = vulkan::toVulkan(desc.addressV);
    createInfo.addressModeW = vulkan::toVulkan(desc.addressW);
    createInfo.mipLodBias = 0.0f;

    // 2-B는 anisotropy·compare를 쓰지 않는다 (texture-contract.md §3.2).
    createInfo.anisotropyEnable = vk::False;
    createInfo.maxAnisotropy = 1.0f;
    createInfo.compareEnable = desc.compareEnabled ? vk::True : vk::False;
    createInfo.compareOp = desc.compareEnabled ? vulkan::toVulkan(desc.compareOp) : vk::CompareOp::eNever;

    // minLod는 0, maxLod는 상한 없음이다. 밉이 하나뿐인 이미지는 Vulkan이
    // 0단계로 고정하므로 1x1 텍스처에도 같은 sampler를 쓸 수 있다.
    createInfo.minLod = 0.0f;
    createInfo.maxLod = VK_LOD_CLAMP_NONE;
    createInfo.borderColor = vk::BorderColor::eFloatTransparentBlack;
    createInfo.unnormalizedCoordinates = vk::False;

    const auto created = vulkan::toVulkanDevice(device).device().createSampler(createInfo);
    VK_CHECK(created.result);

    const Sampler sampler = vulkan::fromVkHandle<SamplerTag>(created.value);
    NXT_LOG_DEBUG(Graphics, Vulkan, "sampler created: sampler={:#x} mag={} min={} mip={} wrap={}/{}/{}",
                  sampler.value(), vk::to_string(createInfo.magFilter), vk::to_string(createInfo.minFilter),
                  vk::to_string(createInfo.mipmapMode), vk::to_string(createInfo.addressModeU),
                  vk::to_string(createInfo.addressModeV), vk::to_string(createInfo.addressModeW));
    return sampler;
}

void destroySampler(const Device& device, const Sampler& sampler) {
    NXT_ASSERT_MSG(sampler.valid(), "유효하지 않은 sampler를 해제하려 했다.");

    vulkan::toVulkanDevice(device).device().destroySampler(vulkan::toVkHandle<vk::Sampler>(sampler));
    NXT_LOG_DEBUG(Graphics, Vulkan, "sampler destroyed: sampler={:#x}", sampler.value());
}

} // namespace nxt::graphics::rhi
