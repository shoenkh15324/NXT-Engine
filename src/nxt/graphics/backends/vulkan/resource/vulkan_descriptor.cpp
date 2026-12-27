#include <array>
#include <cstdint>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/core/vulkan_device.hpp>
#include <nxt/graphics/rhi/resource/descriptor.hpp>
#include <vector>

namespace nxt::graphics::rhi {

DescriptorSetLayout createDescriptorSetLayout(const Device& device, const DescriptorSetLayoutDesc& desc) {
    NXT_ASSERT_MSG(!desc.bindings.empty(), "binding이 하나도 없는 descriptor set layout은 만들 수 없다.");

    std::vector<vk::DescriptorSetLayoutBinding> bindings;
    bindings.reserve(desc.bindings.size());
    for (const DescriptorBinding& binding : desc.bindings) {
        // descriptor 종류별 매핑은 toVulkan이 한다.
        vk::DescriptorSetLayoutBinding vkBinding{};
        vkBinding.binding = binding.binding;
        vkBinding.descriptorType = vulkan::toVulkan(binding.type);
        vkBinding.descriptorCount = binding.count;
        vkBinding.stageFlags = vulkan::toVulkan(binding.stage);
        bindings.push_back(vkBinding);
    }

    vk::DescriptorSetLayoutCreateInfo createInfo{};
    createInfo.bindingCount = static_cast<std::uint32_t>(bindings.size());
    createInfo.pBindings = bindings.data();

    const auto created = vulkan::toVulkanDevice(device).device().createDescriptorSetLayout(createInfo);
    VK_CHECK(created.result);

    const DescriptorSetLayout layout = vulkan::fromVkHandle<DescriptorSetLayoutTag>(created.value);
    NXT_LOG_DEBUG(Graphics, Vulkan, "descriptor set layout created: layout={:#x} bindings={}", layout.value(),
                  bindings.size());
    return layout;
}

void destroyDescriptorSetLayout(const Device& device, const DescriptorSetLayout& layout) {
    NXT_ASSERT_MSG(layout.valid(), "유효하지 않은 descriptor set layout을 해제하려 했다.");

    vulkan::toVulkanDevice(device).device().destroyDescriptorSetLayout(
        vulkan::toVkHandle<vk::DescriptorSetLayout>(layout));
    NXT_LOG_DEBUG(Graphics, Vulkan, "descriptor set layout destroyed: layout={:#x}", layout.value());
}

DescriptorPool createDescriptorPool(const Device& device, const DescriptorPoolDesc& desc) {
    NXT_ASSERT_MSG(desc.maxSets > 0, "set 수가 0인 descriptor pool은 만들 수 없다.");
    NXT_ASSERT_MSG(desc.combinedImageSamplers > 0 || desc.uniformBuffers > 0 || desc.storageBuffers > 0 ||
                       desc.storageImages > 0,
                   "descriptor가 0개인 pipeline pool은 만들 수 없다.");

    std::array<vk::DescriptorPoolSize, 4> sizes{};
    std::uint32_t sizeCount = 0;
    if (desc.combinedImageSamplers > 0) {
        sizes[sizeCount++] =
            vk::DescriptorPoolSize{vk::DescriptorType::eCombinedImageSampler, desc.combinedImageSamplers};
    }
    if (desc.uniformBuffers > 0) {
        sizes[sizeCount++] = vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, desc.uniformBuffers};
    }
    if (desc.storageBuffers > 0) {
        sizes[sizeCount++] = vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, desc.storageBuffers};
    }
    if (desc.storageImages > 0) {
        sizes[sizeCount++] = vk::DescriptorPoolSize{vk::DescriptorType::eStorageImage, desc.storageImages};
    }

    vk::DescriptorPoolCreateInfo createInfo{};
    // 텍스처를 해제할 때 set을 하나씩 돌려주므로 free가 가능해야 한다.
    createInfo.flags = vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet;
    createInfo.maxSets = desc.maxSets;
    createInfo.poolSizeCount = sizeCount;
    createInfo.pPoolSizes = sizes.data();

    const auto created = vulkan::toVulkanDevice(device).device().createDescriptorPool(createInfo);
    VK_CHECK(created.result);

    const DescriptorPool pool = vulkan::fromVkHandle<DescriptorPoolTag>(created.value);
    NXT_LOG_DEBUG(Graphics, Vulkan,
                  "descriptor pool created: pool={:#x} maxSets={} samplers={} uniforms={} storages={} storageImages={}",
                  pool.value(), desc.maxSets, desc.combinedImageSamplers, desc.uniformBuffers, desc.storageBuffers,
                  desc.storageImages);
    return pool;
}

void destroyDescriptorPool(const Device& device, const DescriptorPool& pool) {
    NXT_ASSERT_MSG(pool.valid(), "유효하지 않은 descriptor pool을 해제하려 했다.");

    vulkan::toVulkanDevice(device).device().destroyDescriptorPool(vulkan::toVkHandle<vk::DescriptorPool>(pool));
    NXT_LOG_DEBUG(Graphics, Vulkan, "descriptor pool destroyed: pool={:#x}", pool.value());
}

DescriptorSet allocateDescriptorSet(const Device& device, const DescriptorPool& pool,
                                    const DescriptorSetLayout& layout) {
    NXT_ASSERT_MSG(pool.valid(), "유효하지 않은 descriptor pool에서 set을 발급하려 했다.");
    NXT_ASSERT_MSG(layout.valid(), "유효하지 않은 descriptor set layout으로 set을 발급하려 했다.");

    const vk::DescriptorSetLayout vkLayout = vulkan::toVkHandle<vk::DescriptorSetLayout>(layout);

    vk::DescriptorSetAllocateInfo allocateInfo{};
    allocateInfo.descriptorPool = vulkan::toVkHandle<vk::DescriptorPool>(pool);
    allocateInfo.descriptorSetCount = 1;
    allocateInfo.pSetLayouts = &vkLayout;

    const auto allocated = vulkan::toVulkanDevice(device).device().allocateDescriptorSets(allocateInfo);
    VK_CHECK(allocated.result);
    NXT_ASSERT_MSG(allocated.value.size() == 1, "set을 하나 요청했는데 다른 수가 돌아왔다.");

    const DescriptorSet set = vulkan::fromVkHandle<DescriptorSetTag>(allocated.value.front());
    NXT_LOG_DEBUG(Graphics, Vulkan, "descriptor set allocated: set={:#x} layout={:#x}", set.value(), layout.value());
    return set;
}

void freeDescriptorSet(const Device& device, const DescriptorPool& pool, const DescriptorSet& set) {
    if (!set.valid()) {
        return;
    }

    NXT_ASSERT_MSG(pool.valid(), "유효하지 않은 descriptor pool로 set을 돌려주려 했다.");

    const vk::DescriptorSet vkSet = vulkan::toVkHandle<vk::DescriptorSet>(set);
    vulkan::toVulkanDevice(device).device().freeDescriptorSets(vulkan::toVkHandle<vk::DescriptorPool>(pool), 1, &vkSet);
    NXT_LOG_DEBUG(Graphics, Vulkan, "descriptor set freed: set={:#x}", set.value());
}

void updateCombinedImageSampler(const Device& device, const DescriptorSet& set, std::uint32_t binding,
                                const ImageView& view, const Sampler& sampler, std::uint32_t arrayElement) {
    NXT_ASSERT_MSG(set.valid(), "유효하지 않은 descriptor set을 갱신하려 했다.");
    NXT_ASSERT_MSG(view.valid(), "유효하지 않은 image view를 descriptor에 묶으려 했다.");
    NXT_ASSERT_MSG(sampler.valid(), "유효하지 않은 sampler를 descriptor에 묶으려 했다.");

    // 2-B2의 업로드가 마지막에 전체 밉을 ShaderReadOnlyOptimal로 전이했다. 이 layout이
    // 실제 image layout과 다르면 검증 레이어가 draw에서 거부한다.
    vk::DescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
    imageInfo.imageView = vulkan::toVkHandle<vk::ImageView>(view);
    imageInfo.sampler = vulkan::toVkHandle<vk::Sampler>(sampler);

    vk::WriteDescriptorSet write{};
    write.dstSet = vulkan::toVkHandle<vk::DescriptorSet>(set);
    write.dstBinding = binding;
    write.dstArrayElement = arrayElement;
    write.descriptorCount = 1;
    write.descriptorType = vk::DescriptorType::eCombinedImageSampler;
    write.pImageInfo = &imageInfo;

    vulkan::toVulkanDevice(device).device().updateDescriptorSets(1, &write, 0, nullptr);
}

void updateUniformBuffer(const Device& device, const DescriptorSet& set, std::uint32_t binding, const Buffer& buffer,
                         std::uint64_t offset, std::uint64_t range, std::uint32_t arrayElement) {
    NXT_ASSERT_MSG(set.valid(), "유효하지 않은 descriptor set을 갱신하려 했다.");
    NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 uniform buffer를 descriptor에 묶으려 했다.");
    NXT_ASSERT_MSG(range > 0, "uniform buffer descriptor의 range가 0이다.");

    vk::DescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = vulkan::toVkHandle<vk::Buffer>(buffer);
    bufferInfo.offset = offset;
    bufferInfo.range = range;

    vk::WriteDescriptorSet write{};
    write.dstSet = vulkan::toVkHandle<vk::DescriptorSet>(set);
    write.dstBinding = binding;
    write.dstArrayElement = arrayElement;
    write.descriptorCount = 1;
    write.descriptorType = vk::DescriptorType::eUniformBuffer;
    write.pBufferInfo = &bufferInfo;

    vulkan::toVulkanDevice(device).device().updateDescriptorSets(1, &write, 0, nullptr);
    NXT_LOG_DEBUG(Graphics, Vulkan, "uniform buffer bound: set={:#x} binding={} buffer={:#x} range={}", set.value(),
                  binding, buffer.value(), range);
}

void updateStorageBuffer(const Device& device, const DescriptorSet& set, std::uint32_t binding, const Buffer& buffer,
                         std::uint64_t offset, std::uint64_t range, std::uint32_t arrayElement) {
    NXT_ASSERT_MSG(set.valid(), "유효하지 않은 descriptor set을 갱신하려 했다.");
    NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 storage buffer를 descriptor에 묶으려 했다.");
    NXT_ASSERT_MSG(range > 0, "storage buffer descriptor의 range가 0이다.");

    vk::DescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = vulkan::toVkHandle<vk::Buffer>(buffer);
    bufferInfo.offset = offset;
    bufferInfo.range = range;

    vk::WriteDescriptorSet write{};
    write.dstSet = vulkan::toVkHandle<vk::DescriptorSet>(set);
    write.dstBinding = binding;
    write.dstArrayElement = arrayElement;
    write.descriptorCount = 1;
    write.descriptorType = vk::DescriptorType::eStorageBuffer;
    write.pBufferInfo = &bufferInfo;

    vulkan::toVulkanDevice(device).device().updateDescriptorSets(1, &write, 0, nullptr);
    NXT_LOG_DEBUG(Graphics, Vulkan, "storage buffer bound: set={:#x} binding={} buffer={:#x} range={}", set.value(),
                  binding, buffer.value(), range);
}

void updateStorageImage(const Device& device, const DescriptorSet& set, std::uint32_t binding,
                        const ImageView& view) {
    NXT_ASSERT_MSG(set.valid(), "유효하지 않은 descriptor set을 갱신하려 했다.");
    NXT_ASSERT_MSG(view.valid(), "유효하지 않은 image view를 storage descriptor에 묶으려 했다.");

    vk::DescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = vk::ImageLayout::eGeneral;
    imageInfo.imageView = vulkan::toVkHandle<vk::ImageView>(view);
    imageInfo.sampler = vk::Sampler{};

    vk::WriteDescriptorSet write{};
    write.dstSet = vulkan::toVkHandle<vk::DescriptorSet>(set);
    write.dstBinding = binding;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = vk::DescriptorType::eStorageImage;
    write.pImageInfo = &imageInfo;

    vulkan::toVulkanDevice(device).device().updateDescriptorSets(1, &write, 0, nullptr);
    NXT_LOG_DEBUG(Graphics, Vulkan, "storage image bound: set={:#x} binding={} view={:#x}", set.value(), binding,
                  view.value());
}

} // namespace nxt::graphics::rhi
