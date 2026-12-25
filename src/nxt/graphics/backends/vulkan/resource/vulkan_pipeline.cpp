#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/core/vulkan_device.hpp>
#include <nxt/graphics/rhi/resource/pipeline.hpp>
#include <span>
#include <vector>

namespace nxt::graphics::vulkan {

namespace {

/**
 * @brief 파이프라인이 호환되어야 하는 render pass를 만든다.
 *
 * 파이프라인은 만들 때 render pass가 필요하고, 그 render pass는 그릴 때 encoder가
 * 쓰는 것과 호환되어야 한다. 그래서 frame/vulkan_command_buffer.cpp의
 * createRenderPass()와 부착물·subpass 구성이 같아야 한다. 둘 중 하나만 고치면
 * 그리기에서 pipeline incompatibility가 난다 (phase0.md B4).
 *
 * 이 render pass는 생성 호출이 끝나면 바로 파괴한다. 파이프라인은 render pass
 * 핸들을 보관하지 않고, 호환성은 구조로만 판정하기 때문이다.
 *
 * @param[in] device      render pass를 만들 디바이스.
 * @param[in] colorFormat 색 부착물의 형식.
 * @param[in] depthFormat 깊이 부착물의 형식.
 * @return 만들어진 render pass.
 */
[[nodiscard]]
vk::RenderPass createCompatibleRenderPass(vk::Device device, rhi::Format colorFormat, rhi::Format depthFormat) {
    const bool hasColor = colorFormat != rhi::Format::Undefined;

    std::array<vk::AttachmentDescription, 2> attachments{};
    std::uint32_t attachmentCount = 0;
    std::uint32_t depthAttachmentIndex = 0;

    if (hasColor) {
        attachments[0].format = toVulkan(colorFormat);
        attachments[0].samples = vk::SampleCountFlagBits::e1;
        attachments[0].loadOp = vk::AttachmentLoadOp::eClear;
        attachments[0].storeOp = vk::AttachmentStoreOp::eStore;
        attachments[0].stencilLoadOp = vk::AttachmentLoadOp::eDontCare;
        attachments[0].stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
        attachments[0].initialLayout = vk::ImageLayout::eUndefined;
        attachments[0].finalLayout = vk::ImageLayout::ePresentSrcKHR;
        depthAttachmentIndex = 1;
        attachmentCount = 2;
    }

    attachments[depthAttachmentIndex].format = toVulkan(depthFormat);
    attachments[depthAttachmentIndex].samples = vk::SampleCountFlagBits::e1;
    attachments[depthAttachmentIndex].loadOp = vk::AttachmentLoadOp::eClear;
    attachments[depthAttachmentIndex].storeOp = vk::AttachmentStoreOp::eDontCare;
    attachments[depthAttachmentIndex].stencilLoadOp = vk::AttachmentLoadOp::eDontCare;
    attachments[depthAttachmentIndex].stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    attachments[depthAttachmentIndex].initialLayout = vk::ImageLayout::eUndefined;
    attachments[depthAttachmentIndex].finalLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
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
 * @brief push constant 범위와 descriptor set layout을 가진 pipeline layout을 만든다.
 *
 * descriptor set layout은 호출자가 소유한다. 여기서는 파이프라인 layout을 만드는
 * 동안 그 핸들만 읽는다.
 *
 * @param[in] device     layout을 만들 디바이스.
 * @param[in] ranges     push constant 범위들. size가 0인 범위는 쓰지 않는다.
 * @param[in] setLayouts set 번호 순서의 descriptor set layout들.
 * @return 만들어진 layout. 파이프라인을 파괴할 때 함께 파괴한다.
 */
[[nodiscard]]
vk::PipelineLayout createPipelineLayout(vk::Device device, std::span<const rhi::PushConstantRange> ranges,
                                        std::span<const rhi::DescriptorSetLayout> setLayouts) {
    std::vector<vk::DescriptorSetLayout> vkSetLayouts;
    vkSetLayouts.reserve(setLayouts.size());
    for (const rhi::DescriptorSetLayout& layout : setLayouts) {
        NXT_ASSERT_MSG(layout.valid(), "유효하지 않은 descriptor set layout으로 pipeline을 만들려 했다.");
        vkSetLayouts.push_back(toVkHandle<vk::DescriptorSetLayout>(layout));
    }

    vk::PipelineLayoutCreateInfo createInfo{};
    createInfo.setLayoutCount = static_cast<std::uint32_t>(vkSetLayouts.size());
    createInfo.pSetLayouts = vkSetLayouts.empty() ? nullptr : vkSetLayouts.data();

    std::vector<vk::PushConstantRange> vkRanges;
    for (const rhi::PushConstantRange& range : ranges) {
        if (range.size == 0) {
            continue;
        }
        vk::PushConstantRange vkRange{};
        vkRange.stageFlags = toVulkan(range.stage);
        vkRange.offset = range.offset;
        vkRange.size = range.size;
        vkRanges.push_back(vkRange);
    }
    createInfo.pushConstantRangeCount = static_cast<std::uint32_t>(vkRanges.size());
    createInfo.pPushConstantRanges = vkRanges.empty() ? nullptr : vkRanges.data();

    const auto created = device.createPipelineLayout(createInfo);
    VK_CHECK(created.result);
    return created.value;
}

/**
 * @brief vk::GraphicsPipelineCreateInfo가 가리킬 상태를 한 곳에 모은다.
 *
 * createInfo는 각 상태를 포인터로 가리키고, 정점 속성 배열은 vector가 소유한다.
 * 상태를 지역 변수로 흩어 두면 어느 배열이 먼저 사라지는지 추적해야 하고,
 * 구조체를 복사하면 createInfo의 포인터가 매달린다. 그래서 상태를 한 구조체가
 * 소유하고, createInfo()가 그 멤버만 가리키게 한다.
 *
 * @note 채운 뒤에는 이 구조체를 옮기지 않는다. 포인터가 자기 멤버를 가리킨다.
 */
struct PipelineStates {
    std::array<vk::PipelineShaderStageCreateInfo, 2> stages{};
    std::vector<vk::VertexInputBindingDescription> bindings;
    std::vector<vk::VertexInputAttributeDescription> attributes;
    vk::PipelineVertexInputStateCreateInfo vertexInput{};
    vk::PipelineInputAssemblyStateCreateInfo inputAssembly{};
    vk::PipelineViewportStateCreateInfo viewportState{};
    vk::PipelineRasterizationStateCreateInfo rasterization{};
    vk::PipelineMultisampleStateCreateInfo multisample{};
    vk::PipelineDepthStencilStateCreateInfo depthStencil{};
    vk::PipelineColorBlendAttachmentState blendAttachment{};
    vk::PipelineColorBlendStateCreateInfo colorBlend{};
    std::array<vk::DynamicState, 2> dynamicStates{};
    vk::PipelineDynamicStateCreateInfo dynamicState{};

    /**
     * @brief 모든 상태를 채운 뒤에 호출한다.
     *
     * @param[in] layout     파이프라인이 쓸 pipeline layout.
     * @param[in] renderPass 파이프라인이 호환되어야 하는 render pass.
     * @return 이 구조체의 상태를 가리키는 기술자.
     */
    [[nodiscard]]
    vk::GraphicsPipelineCreateInfo createInfo(vk::PipelineLayout layout, vk::RenderPass renderPass) const noexcept {
        vk::GraphicsPipelineCreateInfo info{};
        info.stageCount = static_cast<std::uint32_t>(stages.size());
        info.pStages = stages.data();
        info.pVertexInputState = &vertexInput;
        info.pInputAssemblyState = &inputAssembly;
        info.pViewportState = &viewportState;
        info.pRasterizationState = &rasterization;
        info.pMultisampleState = &multisample;
        // render pass에 깊이 부착물이 있으므로 이 상태가 반드시 있어야 한다
        // (VUID-VkGraphicsPipelineCreateInfo-renderPass-06053).
        info.pDepthStencilState = &depthStencil;
        info.pColorBlendState = &colorBlend;
        info.pDynamicState = &dynamicState;
        info.layout = layout;
        info.renderPass = renderPass;
        info.subpass = 0;
        info.basePipelineHandle = nullptr;
        info.basePipelineIndex = -1;
        return info;
    }
};

/**
 * @brief 버텍스·프래그먼트 두 단계를 채운다.
 *
 * 진입점 이름은 SPIR-V의 OpEntryPoint와 같아야 한다. Phase 0의 셰이더는 glslc
 * 기본값인 "main"을 쓴다.
 */
void fillShaderStages(PipelineStates& states, const rhi::GraphicsPipelineDesc& desc) {
    states.stages[0].stage = vk::ShaderStageFlagBits::eVertex;
    states.stages[0].module = toVkHandle<vk::ShaderModule>(desc.vertexShader);
    states.stages[0].pName = "main";

    states.stages[1].stage = vk::ShaderStageFlagBits::eFragment;
    states.stages[1].module = toVkHandle<vk::ShaderModule>(desc.fragmentShader);
    states.stages[1].pName = "main";
}

/**
 * @brief rhi::VertexLayout을 정점 입력 상태로 옮긴다.
 *
 * Phase 0은 binding 하나만 쓴다. 모든 attribute가 같은 binding을 가리킨다.
 *
 * @param[in,out] states 채울 상태.
 * @param[in]     layout 옮길 배치.
 */
void fillVertexInput(PipelineStates& states, const rhi::VertexLayout& layout) {
    if (layout.attributes.empty()) {
        states.vertexInput.vertexBindingDescriptionCount = 0;
        states.vertexInput.pVertexBindingDescriptions = nullptr;
        states.vertexInput.vertexAttributeDescriptionCount = 0;
        states.vertexInput.pVertexAttributeDescriptions = nullptr;
        return;
    }

    states.bindings.resize(layout.bindings.size());
    for (std::size_t index = 0; index < states.bindings.size(); ++index) {
        const rhi::VertexBufferBinding& source = layout.bindings[index];
        vk::VertexInputBindingDescription& target = states.bindings[index];
        target.binding = source.binding;
        target.stride = source.stride;
        target.inputRate = (source.inputRate == rhi::VertexInputRate::Instance) ? vk::VertexInputRate::eInstance
                                                                                : vk::VertexInputRate::eVertex;
    }

    states.attributes.resize(layout.attributes.size());
    for (std::size_t index = 0; index < states.attributes.size(); ++index) {
        const rhi::VertexAttribute& source = layout.attributes[index];
        vk::VertexInputAttributeDescription& target = states.attributes[index];
        target.location = source.location;
        target.binding = source.binding;
        target.format = toVulkan(source.format);
        target.offset = source.offset;
    }

    states.vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(states.bindings.size());
    states.vertexInput.pVertexBindingDescriptions = states.bindings.empty() ? nullptr : states.bindings.data();
    states.vertexInput.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(states.attributes.size());
    states.vertexInput.pVertexAttributeDescriptions = states.attributes.data();
}

/**
 * @brief 기술자에서 정해지는 나머지 상태를 채운다.
 *
 * 토폴로지와 래스터라이저 상태 말고는 Phase 0에서 값이 하나뿐이라 상수로 둔다.
 * viewport와 scissor는 동적 상태다. 파이프라인에 크기를 박지 않으므로 창 크기가
 * 바뀌어도 다시 만들 필요가 없고, 대신 encoder가 draw 전에 setViewport() 와
 * setScissor()로 값을 넣는다 (frame.md §6).
 *
 * @param[in,out] states 채울 상태.
 * @param[in]     desc   토폴로지와 래스터라이저 상태를 읽을 기술자.
 */
void fillFixedStates(PipelineStates& states, const rhi::GraphicsPipelineDesc& desc) {
    states.inputAssembly.topology = toVulkan(desc.topology);
    states.inputAssembly.primitiveRestartEnable = vk::False;

    states.viewportState.viewportCount = 1;
    states.viewportState.scissorCount = 1;

    states.rasterization.depthClampEnable = vk::False;
    states.rasterization.rasterizerDiscardEnable = vk::False;
    states.rasterization.polygonMode = vk::PolygonMode::eFill;
    states.rasterization.cullMode = toVulkan(desc.rasterizer.cullMode);
    states.rasterization.frontFace = toVulkan(desc.rasterizer.frontFace);

    states.rasterization.depthBiasEnable = desc.rasterizer.depthBiasEnable ? vk::True : vk::False;
    states.rasterization.depthBiasConstantFactor = desc.rasterizer.depthBiasConstantFactor;
    states.rasterization.depthBiasSlopeFactor = desc.rasterizer.depthBiasSlopeFactor;
    states.rasterization.depthBiasClamp = desc.rasterizer.depthBiasClamp;

    states.rasterization.lineWidth = 1.0f;

    states.multisample.rasterizationSamples = vk::SampleCountFlagBits::e1;
    states.multisample.sampleShadingEnable = vk::False;

    const bool hasColor = desc.colorFormat != rhi::Format::Undefined;
    if (hasColor) {
        states.blendAttachment.blendEnable = desc.blendEnabled ? vk::True : vk::False;
        states.blendAttachment.srcColorBlendFactor = vk::BlendFactor::eSrcAlpha;
        states.blendAttachment.dstColorBlendFactor = vk::BlendFactor::eOneMinusSrcAlpha;
        states.blendAttachment.colorBlendOp = vk::BlendOp::eAdd;
        states.blendAttachment.srcAlphaBlendFactor = vk::BlendFactor::eOne;
        states.blendAttachment.dstAlphaBlendFactor = vk::BlendFactor::eZero;
        states.blendAttachment.alphaBlendOp = vk::BlendOp::eAdd;
        states.blendAttachment.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                                                vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    }

    states.colorBlend.logicOpEnable = vk::False;
    states.colorBlend.attachmentCount = hasColor ? 1u : 0u;
    states.colorBlend.pAttachments = hasColor ? &states.blendAttachment : nullptr;

    states.dynamicStates = {vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    states.dynamicState.dynamicStateCount = static_cast<std::uint32_t>(states.dynamicStates.size());
    states.dynamicState.pDynamicStates = states.dynamicStates.data();
}

/**
 * @brief 깊이 테스트와 깊이 쓰기 상태를 채운다.
 *
 * stencil은 Phase 0에서 쓰지 않으므로 끈다. 깊이 비교 함수만 기술자에서 온다 —
 * 깊이 형식이 D32SFloatS8Uint든 D24UnormS8Uint든 비교 방식은 같다.
 *
 * @param[in,out] states 채울 상태.
 * @param[in]     desc   깊이 상태를 읽을 기술자.
 */
void fillDepthState(PipelineStates& states, const rhi::GraphicsPipelineDesc& desc) {
    states.depthStencil.depthTestEnable = desc.depth.testEnabled ? vk::True : vk::False;
    states.depthStencil.depthWriteEnable = desc.depth.writeEnabled ? vk::True : vk::False;
    states.depthStencil.depthCompareOp = toVulkan(desc.depth.compareOp);
    states.depthStencil.depthBoundsTestEnable = vk::False;
    states.depthStencil.stencilTestEnable = vk::False;
}

/**
 * @brief 만든 파이프라인과 그 layout이다.
 *
 * layout은 push constant 명령에 필요하므로 파이프라인과 함께 돌려준다.
 * 호출자가 파이프라인을 파괴할 때 layout도 함께 파괴해야 한다.
 */
struct CreatedGraphicsPipeline {
    vk::Pipeline pipeline{};
    vk::PipelineLayout layout{};
};

/// @brief 만든 compute 파이프라인과 그 layout이다.
struct CreatedComputePipeline {
    vk::Pipeline pipeline{};
    vk::PipelineLayout layout{};
};

/**
 * @brief 파이프라인을 만들고 vk 핸들을 돌려준다.
 *
 * 호환용 render pass는 생성 호출에서만 쓰이므로 여기서 만들고 바로 파괴한다.
 * layout은 push constant 명령에 필요하므로 파이프라인과 함께 돌려준다.
 * 파이프라인은 render pass 핸들을 보관하지 않는다.
 *
 * @param[in] device 파이프라인을 만들 디바이스.
 * @param[in] desc   파이프라인 설정.
 * @return 만들어진 파이프라인과 그 layout.
 */
[[nodiscard]]
CreatedGraphicsPipeline createGraphicsPipelineHandle(vk::Device device, const rhi::GraphicsPipelineDesc& desc) {
    const vk::RenderPass renderPass = createCompatibleRenderPass(device, desc.colorFormat, desc.depthFormat);
    const vk::PipelineLayout layout = createPipelineLayout(device, desc.pushConstants, desc.descriptorSetLayouts);

    PipelineStates states;
    fillShaderStages(states, desc);
    fillVertexInput(states, desc.vertexLayout);
    fillFixedStates(states, desc);
    fillDepthState(states, desc);

    const auto created = device.createGraphicsPipeline(nullptr, states.createInfo(layout, renderPass));

    if (created.result != vk::Result::eSuccess) {
        device.destroyPipelineLayout(layout);
    }
    device.destroyRenderPass(renderPass);

    VK_CHECK(created.result);
    return CreatedGraphicsPipeline{.pipeline = created.value, .layout = layout};
}

/**
 * @brief compute 파이프라인을 만들고 vk 핸들을 돌려준다.
 *
 * compute 파이프라인은 render pass와 호환될 필요가 없으므로 호환용 render pass를
 * 만들지 않는다. layout은 push constant 명령에 쓰므로 파이프라인과 함께 돌려준다.
 *
 * @param[in] device 파이프라인을 만들 디바이스.
 * @param[in] desc   compute 셰이더·push constant 범위·descriptor set layout 설정.
 * @return 만들어진 compute 파이프라인과 그 layout.
 */
[[nodiscard]]
CreatedComputePipeline createComputePipelineHandle(vk::Device device, const rhi::ComputePipelineDesc& desc) {
    const vk::PipelineLayout layout = createPipelineLayout(device, desc.pushConstants, desc.descriptorSetLayouts);

    vk::ComputePipelineCreateInfo createInfo{};
    createInfo.stage.stage = vk::ShaderStageFlagBits::eCompute;
    createInfo.stage.module = toVkHandle<vk::ShaderModule>(desc.computeShader);
    createInfo.stage.pName = "main";
    createInfo.layout = layout;

    const auto created = device.createComputePipelines(nullptr, createInfo);
    if (created.result != vk::Result::eSuccess) {
        device.destroyPipelineLayout(layout);
    }

    VK_CHECK(created.result);
    NXT_ASSERT_MSG(created.value.size() == 1, "compute 파이프라인을 하나 요청했는데 다른 수가 돌아왔다.");
    return CreatedComputePipeline{.pipeline = created.value.front(), .layout = layout};
}

} // namespace

} // namespace nxt::graphics::vulkan

namespace nxt::graphics::rhi {

GraphicsPipeline createGraphicsPipeline(const Device& device, const GraphicsPipelineDesc& desc) {
    NXT_ASSERT_MSG(desc.vertexShader.valid(), "유효하지 않은 vertex shader로 pipeline을 만들려 했다.");
    NXT_ASSERT_MSG(desc.fragmentShader.valid(), "유효하지 않은 fragment shader로 pipeline을 만들려 했다.");
    NXT_ASSERT_MSG(desc.depthFormat != Format::Undefined, "깊이 부착물의 형식이 정해지지 않았다.");
    NXT_ASSERT_MSG(desc.vertexLayout.attributes.empty() || !desc.vertexLayout.bindings.empty(),
                   "속성이 있는데 vertex binding이 없는 layout으로 pipeline을 만들 수 없다.");
    for (std::size_t index = 0; index < desc.vertexLayout.bindings.size(); ++index) {
        NXT_ASSERT_MSG(desc.vertexLayout.bindings[index].stride > 0, "vertex binding의 stride는 0일 수 없다.");
    }

    const vk::Device vkDevice = vulkan::toVulkanDevice(device).device();
    const auto created = vulkan::createGraphicsPipelineHandle(vkDevice, desc);

    const GraphicsPipeline pipeline = vulkan::fromVkHandle<GraphicsPipelineTag>(created.pipeline);

    // Vulkan은 파이프라인에서 layout을 되찾는 API를 주지 않는다. push constant
    // 명령에 필요하므로 디바이스가 파이프라인별로 기억한다.
    vulkan::toVulkanDevice(device).registerPipelineLayout(pipeline.value(), created.layout);

    NXT_LOG_DEBUG(Graphics, Vulkan, "graphics pipeline created: pipeline={:#x}", pipeline.value());
    return pipeline;
}

ComputePipeline createComputePipeline(const Device& device, const ComputePipelineDesc& desc) {
    NXT_ASSERT_MSG(desc.computeShader.valid(), "유효하지 않은 compute shader로 pipeline을 만들려 했다.");

    const vk::Device vkDevice = vulkan::toVulkanDevice(device).device();
    const auto created = vulkan::createComputePipelineHandle(vkDevice, desc);

    const ComputePipeline pipeline = vulkan::fromVkHandle<ComputePipelineTag>(created.pipeline);
    vulkan::toVulkanDevice(device).registerPipelineLayout(pipeline.value(), created.layout);

    NXT_LOG_DEBUG(Graphics, Vulkan, "compute pipeline created: pipeline={:#x}", pipeline.value());
    return pipeline;
}

void destroyGraphicsPipeline(const Device& device, const GraphicsPipeline& pipeline) {
    NXT_ASSERT_MSG(pipeline.valid(), "유효하지 않은 graphics pipeline을 해제하려 했다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);
    const vk::Pipeline vkPipeline = vulkan::toVkHandle<vk::Pipeline>(pipeline);
    const vk::PipelineLayout layout = vulkanDevice.takePipelineLayout(pipeline.value());

    vulkanDevice.device().destroyPipeline(vkPipeline);
    if (layout) {
        vulkanDevice.device().destroyPipelineLayout(layout);
    }

    NXT_LOG_DEBUG(Graphics, Vulkan, "graphics pipeline destroyed: pipeline={:#x}", pipeline.value());
}

void destroyComputePipeline(const Device& device, const ComputePipeline& pipeline) {
    NXT_ASSERT_MSG(pipeline.valid(), "유효하지 않은 compute pipeline을 해제하려 했다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);
    const vk::Pipeline vkPipeline = vulkan::toVkHandle<vk::Pipeline>(pipeline);
    const vk::PipelineLayout layout = vulkanDevice.takePipelineLayout(pipeline.value());

    vulkanDevice.device().destroyPipeline(vkPipeline);
    if (layout) {
        vulkanDevice.device().destroyPipelineLayout(layout);
    }

    NXT_LOG_DEBUG(Graphics, Vulkan, "compute pipeline destroyed: pipeline={:#x}", pipeline.value());
}

} // namespace nxt::graphics::rhi
