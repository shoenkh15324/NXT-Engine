#include <array>
#include <cstdint>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/frame/vulkan_render_pass.hpp>

namespace nxt::graphics::vulkan::detail {

namespace {

[[nodiscard]]
vk::AttachmentLoadOp toVkLoadOp(rhi::AttachmentLoadOp loadOp) noexcept {
    switch (loadOp) {
        case rhi::AttachmentLoadOp::Clear:
            return vk::AttachmentLoadOp::eClear;
        case rhi::AttachmentLoadOp::Load:
            return vk::AttachmentLoadOp::eLoad;
        case rhi::AttachmentLoadOp::DontCare:
            return vk::AttachmentLoadOp::eDontCare;
    }
    return vk::AttachmentLoadOp::eClear;
}

} // namespace

vk::RenderPass createRenderPass(vk::Device device, const rhi::RenderPassDesc& desc) {
    const bool hasColor = desc.colorFormat != rhi::Format::Undefined;

    std::array<vk::AttachmentDescription, 2> attachments{};
    std::uint32_t attachmentCount = 0;
    std::uint32_t depthAttachmentIndex = 0;

    if (hasColor) {
        attachments[0].format = toVulkan(desc.colorFormat);
        attachments[0].samples = vk::SampleCountFlagBits::e1;
        attachments[0].loadOp = toVkLoadOp(desc.colorLoadOp);
        attachments[0].storeOp = vk::AttachmentStoreOp::eStore;
        attachments[0].stencilLoadOp = vk::AttachmentLoadOp::eDontCare;
        attachments[0].stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
        attachments[0].initialLayout =
            (desc.colorLoadOp == rhi::AttachmentLoadOp::Load ? vk::ImageLayout::eColorAttachmentOptimal
                                                             : vk::ImageLayout::eUndefined);
        attachments[0].finalLayout = toVulkan(desc.colorFinalLayout);
        depthAttachmentIndex = 1;
        attachmentCount = 2;
    }

    attachments[depthAttachmentIndex].format = toVulkan(desc.depthFormat);
    attachments[depthAttachmentIndex].samples = vk::SampleCountFlagBits::e1;
    attachments[depthAttachmentIndex].loadOp = toVkLoadOp(desc.depthLoadOp);
    attachments[depthAttachmentIndex].storeOp =
        desc.storeDepth ? vk::AttachmentStoreOp::eStore : vk::AttachmentStoreOp::eDontCare;
    attachments[depthAttachmentIndex].stencilLoadOp = vk::AttachmentLoadOp::eDontCare;
    attachments[depthAttachmentIndex].stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    attachments[depthAttachmentIndex].initialLayout =
        (desc.depthLoadOp == rhi::AttachmentLoadOp::Load ? vk::ImageLayout::eDepthStencilAttachmentOptimal
                                                         : vk::ImageLayout::eUndefined);
    attachments[depthAttachmentIndex].finalLayout = toVulkan(desc.depthFinalLayout);
    if (!hasColor) {
        attachmentCount = 1;
    }

    vk::AttachmentReference colorReference{};
    colorReference.attachment = 0;
    colorReference.layout = vk::ImageLayout::eColorAttachmentOptimal;

    vk::AttachmentReference depthReference{};
    depthReference.attachment = depthAttachmentIndex;
    depthReference.layout = vk::ImageLayout::eDepthStencilAttachmentOptimal;

    vk::SubpassDescription subpass{};
    subpass.pipelineBindPoint = vk::PipelineBindPoint::eGraphics;
    subpass.colorAttachmentCount = hasColor ? 1u : 0u;
    subpass.pColorAttachments = hasColor ? &colorReference : nullptr;
    subpass.pDepthStencilAttachment = &depthReference;

    vk::PipelineStageFlags attachmentStages = vk::PipelineStageFlagBits::eLateFragmentTests;
    vk::AccessFlags attachmentAccess =
        vk::AccessFlagBits::eDepthStencilAttachmentRead | vk::AccessFlagBits::eDepthStencilAttachmentWrite;
    if (hasColor) {
        attachmentStages = attachmentStages | vk::PipelineStageFlagBits::eColorAttachmentOutput;
        attachmentAccess =
            attachmentAccess | vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite;
    }

    std::array<vk::SubpassDependency, 2> dependencies{};
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = attachmentStages;
    dependencies[0].dstStageMask = attachmentStages;
    dependencies[0].srcAccessMask = attachmentAccess;
    dependencies[0].dstAccessMask = attachmentAccess;
    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = attachmentStages;
    dependencies[1].dstStageMask = attachmentStages | vk::PipelineStageFlagBits::eBottomOfPipe;
    dependencies[1].srcAccessMask = attachmentAccess;
    dependencies[1].dstAccessMask = attachmentAccess;

    vk::RenderPassCreateInfo createInfo{};
    createInfo.attachmentCount = attachmentCount;
    createInfo.pAttachments = attachments.data();
    createInfo.subpassCount = 1;
    createInfo.pSubpasses = &subpass;
    createInfo.dependencyCount = static_cast<std::uint32_t>(dependencies.size());
    createInfo.pDependencies = dependencies.data();

    const auto created = device.createRenderPass(createInfo);
    VK_CHECK(created.result);
    return created.value;
}

/**
 * @brief 색 부착물과 깊이 부착물을 붙인 framebuffer를 만든다.
 *
 * attachment 순서는 render pass의 attachment 순서와 같아야 한다. 0번이 색,
 * 1번이 깊이다.
 *
 * @param[in] device     framebuffer를 만들 디바이스.
 * @param[in] renderPass 이 framebuffer가 쓰는 render pass.
 * @param[in] color      색 부착물로 쓸 view.
 * @param[in] depth      깊이 부착물로 쓸 view.
 * @param[in] extent     framebuffer의 크기.
 * @return 만들어진 framebuffer.
 */
[[nodiscard]]
vk::Framebuffer createFramebuffer(vk::Device device, vk::RenderPass renderPass, vk::ImageView color,
                                  vk::ImageView depth, const rhi::Extent2D& extent, bool hasColor) {
    std::array<vk::ImageView, 2> attachments{};
    std::uint32_t attachmentCount = 0;
    if (hasColor) {
        attachments[attachmentCount++] = color;
    }
    attachments[attachmentCount++] = depth;

    vk::FramebufferCreateInfo createInfo{};
    createInfo.renderPass = renderPass;
    createInfo.attachmentCount = attachmentCount;
    createInfo.pAttachments = attachments.data();
    createInfo.width = extent.width;
    createInfo.height = extent.height;
    createInfo.layers = 1;

    const auto created = device.createFramebuffer(createInfo);
    VK_CHECK(created.result);
    return created.value;
}

} // namespace nxt::graphics::vulkan::detail
