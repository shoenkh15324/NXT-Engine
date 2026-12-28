#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_check.hpp>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/backends/vulkan/core/vulkan_device.hpp>
#include <nxt/graphics/rhi/core/device.hpp>
#include <nxt/graphics/rhi/frame/command_buffer.hpp>
#include <vector>

namespace nxt::graphics::vulkan {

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

/// @brief render pass 캐시 키이다. 형식·종료 layout·load op에만 달려 있다.
struct RenderPassKey {
    rhi::Format colorFormat{rhi::Format::Undefined};
    rhi::Format depthFormat{rhi::Format::Undefined};
    rhi::ImageLayout colorFinalLayout{rhi::ImageLayout::Undefined};
    rhi::ImageLayout depthFinalLayout{rhi::ImageLayout::Undefined};
    rhi::AttachmentLoadOp colorLoadOp{rhi::AttachmentLoadOp::Clear};
    rhi::AttachmentLoadOp depthLoadOp{rhi::AttachmentLoadOp::Clear};
    bool storeDepth{false};

    auto operator<=>(const RenderPassKey&) const = default;
};

/// @brief framebuffer 캐시 키이다. render pass와 view 조합, 크기에 묶인다.
struct FramebufferKey {
    std::uint64_t renderPass{0};
    std::uint64_t color{0};
    std::uint64_t depth{0};
    std::uint32_t width{0};
    std::uint32_t height{0};

    auto operator<=>(const FramebufferKey&) const = default;
};

template <typename VkHandle>
[[nodiscard]]
std::uint64_t handleValue(VkHandle handle) noexcept {
    return reinterpret_cast<std::uint64_t>(static_cast<typename VkHandle::CType>(handle));
}

/**
 * @brief 색 부착물과 깊이 부착물을 가진 render pass를 만든다.
 *
 * Phase 0은 단일 render pass다 (rhi.md §10). load op과 store op을 인자로 받지 않는
 * 이유는 값이 하나뿐이어서다 — swapchain 이미지의 내용은 acquire할 때마다 보장되지
 * 않으므로 매 프레임 clear할 수밖에 없고, 제시할 결과는 반드시 남겨야 한다
 * (frame.md §4). 깊이는 그리기 중에만 쓰이므로 clear하고 남기지 않는다.
 *
 * backend의 resource/vulkan_pipeline.cpp에 있는 createCompatibleRenderPass()와 부착물 ·
 * subpass 구성이 같아야 한다. 한쪽만 고치면 그리기에서 pipeline incompatibility가 난다.
 *
 * @param[in] device render pass를 만들 디바이스.
 * @param[in] desc   부착물 형식·종료 layout·load op·깊이 저장 여부이다. 형식은 view 핸들로는
 *                   조회할 수 없어 호출자가 준 desc에서 읽는다.
 * @return 만들어진 render pass.
 */
[[nodiscard]]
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

/**
 * @brief rhi::CommandEncoder의 Vulkan 구현이다.
 *
 * render pass는 이 객체가 들고 있는다. 부착물 형식만으로 정해지고 image view와 무관하므로
 * swapchain을 재생성해도 그대로 쓸 수 있다. 반면 framebuffer는 특정 view에 묶이는데
 * 그 view는 swapchain이 재생성할 때마다 파괴되므로 캐시하지 않고 pass마다 만든다.
 * 드라이버 호출 두 번은 측정된 병목이 아니다 (CODING_RULES.md §16).
 *
 * @note framebuffer와 render pass는 키로 캐시하고 encoder 소멸자에서 파괴한다.
 *       한 커맨드 버퍼에 패스가 여러 개 들어갈 수 있어(4-A5) 패스 사이에서
 *       파괴하면 recording 중인 command buffer가 참조하는 대상이 사라진다
 *       (VUID-vkEndCommandBuffer-commandBuffer-00059).
 *
 * @note 이 클래스는 rhi::CommandEncoder::create()만 만든다. 다른 TU가 이름을 알
 *       필요가 없어 헤더를 두지 않는다.
 * @note rhi::CommandEncoder::create()가 이 클래스를 만들어 unique_ptr로 돌려준다.
 *       직접 만들지 않는다.
 */
class VulkanCommandEncoder final : public rhi::CommandEncoder {
public:
    VulkanCommandEncoder(const VulkanDevice& device, vk::CommandBuffer commandBuffer) noexcept
        : device_{device}, commandBuffer_{commandBuffer} {}

    ~VulkanCommandEncoder() override {
        // 캐시한 render pass와 framebuffer는 여기서만 파괴한다.
        // 프레임 루프가 이 레인의 fence를 기다리고 device.waitIdle()까지 마친 뒤에
        // 부른다 — 그 전에 부르면 실행 중인 명령이 참조하는 대상을 파괴한다.
        for (const auto& entry : framebufferCache_) {
            device_.device().destroyFramebuffer(entry.second);
        }
        framebufferCache_.clear();
        for (const auto& entry : renderPassCache_) {
            device_.device().destroyRenderPass(entry.second);
        }
        renderPassCache_.clear();
    }

    VulkanCommandEncoder(const VulkanCommandEncoder&) = delete;
    VulkanCommandEncoder& operator=(const VulkanCommandEncoder&) = delete;

    void beginRenderPass(const rhi::RenderPassDesc& desc) override {
        const bool hasColor = desc.colorFormat != rhi::Format::Undefined;
        NXT_ASSERT_MSG(!hasColor || desc.color.valid(),
                       "유효하지 않은 color attachment로 render pass를 시작하려 했다.");
        NXT_ASSERT_MSG(desc.depth.valid(), "유효하지 않은 depth attachment로 render pass를 시작하려 했다.");
        NXT_ASSERT_MSG(desc.depthFormat != rhi::Format::Undefined, "depth attachment의 형식이 정해지지 않았다.");
        NXT_ASSERT_MSG((desc.extent.width > 0) && (desc.extent.height > 0), "render area의 크기가 0이다.");
        NXT_ASSERT_MSG(!passActive_, "이전 render pass를 끝내지 않고 다시 시작하려 했다.");
        boundPipeline_ = rhi::GraphicsPipeline{};
        boundComputePipeline_ = rhi::ComputePipeline{};
        boundPipelineKind_ = PipelineKind::None;

        // render pass는 형식·종료 layout·load op에만 달려 있다. 한 커맨드 버퍼에
        // 패스가 여러 개 들어갈 수 있어(4-A5) 이전 패스를 여기서 파괴하지 않고
        // 키로 캐시한다. 파괴는 이 레인의 fence를 기다린 뒤의 소멸자로 미룬다.
        const RenderPassKey renderPassKey{.colorFormat = desc.colorFormat,
                                          .depthFormat = desc.depthFormat,
                                          .colorFinalLayout = desc.colorFinalLayout,
                                          .depthFinalLayout = desc.depthFinalLayout,
                                          .colorLoadOp = desc.colorLoadOp,
                                          .depthLoadOp = desc.depthLoadOp,
                                          .storeDepth = desc.storeDepth};
        const auto renderPassIt = renderPassCache_.find(renderPassKey);
        const vk::RenderPass renderPass =
            (renderPassIt != renderPassCache_.end())
                ? renderPassIt->second
                : renderPassCache_.emplace(renderPassKey, createRenderPass(device_.device(), desc)).first->second;

        const vk::ImageView color = hasColor ? toVkHandle<vk::ImageView>(desc.color) : vk::ImageView{};
        const vk::ImageView depth = toVkHandle<vk::ImageView>(desc.depth);
        const FramebufferKey framebufferKey{
            .renderPass = handleValue(renderPass),
            .color = handleValue(color),
            .depth = handleValue(depth),
            .width = desc.extent.width,
            .height = desc.extent.height,
        };
        const auto framebufferIt = framebufferCache_.find(framebufferKey);
        const vk::Framebuffer framebuffer =
            (framebufferIt != framebufferCache_.end())
                ? framebufferIt->second
                : framebufferCache_
                      .emplace(framebufferKey,
                               createFramebuffer(device_.device(), renderPass, color, depth, desc.extent, hasColor))
                      .first->second;

        // 첨부물 순서는 render pass와 같아야 한다. 0번이 색, 1번이 깊이다.
        std::array<vk::ClearValue, 2> clearValues{};
        if (hasColor) {
            clearValues[0] = vk::ClearValue{vk::ClearColorValue{desc.clearColor.red, desc.clearColor.green,
                                                                desc.clearColor.blue, desc.clearColor.alpha}};
            clearValues[1] = vk::ClearValue{vk::ClearDepthStencilValue{desc.clearDepth, 0}};
        } else {
            clearValues[0] = vk::ClearValue{vk::ClearDepthStencilValue{desc.clearDepth, 0}};
        }

        vk::RenderPassBeginInfo beginInfo{};
        beginInfo.renderPass = renderPass;
        beginInfo.framebuffer = framebuffer;
        beginInfo.renderArea = vk::Rect2D{vk::Offset2D{0, 0}, vk::Extent2D{desc.extent.width, desc.extent.height}};
        beginInfo.clearValueCount = hasColor ? 2u : 1u;
        beginInfo.pClearValues = clearValues.data();

        commandBuffer_.beginRenderPass(beginInfo, vk::SubpassContents::eInline);
        passActive_ = true;
    }

    void endRenderPass() override {
        NXT_ASSERT_MSG(passActive_, "시작하지 않은 render pass를 끝내려 했다.");

        commandBuffer_.endRenderPass();

        // render pass와 framebuffer는 캐시에 남긴다. 파괴는 encoder 소멸자에서만 한다.
        passActive_ = false;
        boundPipeline_ = rhi::GraphicsPipeline{};
        boundComputePipeline_ = rhi::ComputePipeline{};
        boundPipelineKind_ = PipelineKind::None;
    }

    void setPipeline(const rhi::GraphicsPipeline& pipeline) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 pipeline을 묶으려 했다.");
        NXT_ASSERT_MSG(pipeline.valid(), "유효하지 않은 pipeline을 묶으려 했다.");

        commandBuffer_.bindPipeline(vk::PipelineBindPoint::eGraphics, toVkHandle<vk::Pipeline>(pipeline));
        boundPipeline_ = pipeline;
        boundPipelineKind_ = PipelineKind::Graphics;
    }

    void setComputePipeline(const rhi::ComputePipeline& pipeline) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 compute pipeline을 묶으려 했다.");
        NXT_ASSERT_MSG(pipeline.valid(), "유효하지 않은 compute pipeline을 묶으려 했다.");

        commandBuffer_.bindPipeline(vk::PipelineBindPoint::eCompute, toVkHandle<vk::Pipeline>(pipeline));
        boundComputePipeline_ = pipeline;
        boundPipeline_ = rhi::GraphicsPipeline{};
        boundPipelineKind_ = PipelineKind::Compute;
    }

    void bindDescriptorSet(const rhi::DescriptorSet& set, std::uint32_t firstSet) override {
        NXT_ASSERT_MSG(set.valid(), "유효하지 않은 descriptor set을 묶으려 했다.");

        const bool graphics = (boundPipelineKind_ == PipelineKind::Graphics) && passActive_ && boundPipeline_.valid();
        const bool compute =
            (boundPipelineKind_ == PipelineKind::Compute) && !passActive_ && boundComputePipeline_.valid();
        NXT_ASSERT_MSG(graphics || compute, "pipeline을 묶기 전에 descriptor set을 묶으려 했다.");

        const vk::PipelineLayout layout = graphics ? device_.pipelineLayout(boundPipeline_.value())
                                                   : device_.pipelineLayout(boundComputePipeline_.value());
        NXT_ASSERT_MSG(static_cast<bool>(layout), "pipeline layout을 찾지 못했다.");

        const vk::DescriptorSet vkSet = toVkHandle<vk::DescriptorSet>(set);
        commandBuffer_.bindDescriptorSets(graphics ? vk::PipelineBindPoint::eGraphics : vk::PipelineBindPoint::eCompute,
                                          layout, firstSet, 1, &vkSet, 0, nullptr);
    }

    void setViewport(const rhi::Extent2D& extent) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 viewport를 정하려 했다.");
        NXT_ASSERT_MSG((extent.width > 0) && (extent.height > 0), "viewport의 크기가 0이다.");

        // 깊이 범위는 [0, 1]이다. Vulkan의 clip 공간 z와 같다.
        const vk::Viewport viewport{0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height),
                                    0.0f, 1.0f};
        commandBuffer_.setViewport(0, viewport);
    }

    void setScissor(const rhi::Extent2D& extent) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 scissor를 정하려 했다.");
        NXT_ASSERT_MSG((extent.width > 0) && (extent.height > 0), "scissor의 크기가 0이다.");

        commandBuffer_.setScissor(0, vk::Rect2D{vk::Offset2D{0, 0}, vk::Extent2D{extent.width, extent.height}});
    }

    void setVertexBuffer(std::uint32_t binding, const rhi::Buffer& buffer) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 vertex buffer를 묶으려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 vertex buffer를 묶으려 했다.");

        // Phase 0은 버퍼 앞에서부터 그리므로 오프셋은 0이다.
        const std::array<vk::Buffer, 1> buffers{toVkHandle<vk::Buffer>(buffer)};
        const std::array<vk::DeviceSize, 1> offsets{0};
        commandBuffer_.bindVertexBuffers(binding, buffers, offsets);
    }

    void copyBuffer(const rhi::Buffer& source, const rhi::Buffer& destination, const rhi::BufferCopy& region) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 buffer copy를 기록하려 했다.");
        NXT_ASSERT_MSG(source.valid(), "유효하지 않은 source buffer에서 복사하려 했다.");
        NXT_ASSERT_MSG(destination.valid(), "유효하지 않은 destination buffer로 복사하려 했다.");
        NXT_ASSERT_MSG(region.size > 0, "0바이트 buffer copy를 기록하려 했다.");
        NXT_ASSERT_MSG(((region.srcOffset % 4) == 0) && ((region.dstOffset % 4) == 0) && ((region.size % 4) == 0),
                       "buffer copy의 offset과 size는 4바이트 배수여야 한다.");

        vk::BufferCopy copy{};
        copy.srcOffset = region.srcOffset;
        copy.dstOffset = region.dstOffset;
        copy.size = region.size;

        commandBuffer_.copyBuffer(toVkHandle<vk::Buffer>(source), toVkHandle<vk::Buffer>(destination), copy);
    }

    void bufferBarrier(const rhi::Buffer& buffer, const rhi::BufferBarrier& barrier) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 buffer barrier를 기록하려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 buffer에 barrier를 기록하려 했다.");

        vk::BufferMemoryBarrier memoryBarrier{};
        memoryBarrier.srcAccessMask = toVulkan(barrier.sourceAccess);
        memoryBarrier.dstAccessMask = toVulkan(barrier.destinationAccess);
        memoryBarrier.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
        memoryBarrier.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
        memoryBarrier.buffer = toVkHandle<vk::Buffer>(buffer);
        memoryBarrier.offset = 0;
        memoryBarrier.size = VK_WHOLE_SIZE;

        commandBuffer_.pipelineBarrier(toVulkan(barrier.sourceStage), toVulkan(barrier.destinationStage),
                                       vk::DependencyFlags{}, 0, nullptr, 1, &memoryBarrier, 0, nullptr);
    }

    void copyBufferToImage(const rhi::Buffer& source, const rhi::Image& destination,
                           const rhi::BufferImageCopy& region) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 buffer-to-image copy를 기록하려 했다.");
        NXT_ASSERT_MSG(source.valid(), "유효하지 않은 source buffer에서 이미지로 복사하려 했다.");
        NXT_ASSERT_MSG(destination.valid(), "유효하지 않은 destination image로 복사하려 했다.");
        NXT_ASSERT_MSG((region.bufferOffset % 4) == 0, "buffer-to-image copy의 offset은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((region.imageExtent.width > 0) && (region.imageExtent.height > 0),
                       "buffer-to-image copy의 크기가 0이다.");
        NXT_ASSERT_MSG(region.layerCount > 0, "buffer-to-image copy의 레이어 범위가 0이다.");

        vk::BufferImageCopy copy{};
        copy.bufferOffset = region.bufferOffset;
        copy.bufferRowLength = region.bufferRowLength;
        copy.bufferImageHeight = region.bufferImageHeight;
        copy.imageSubresource.aspectMask = vk::ImageAspectFlagBits::eColor;
        copy.imageSubresource.mipLevel = region.mipLevel;
        copy.imageSubresource.baseArrayLayer = region.baseArrayLayer;
        copy.imageSubresource.layerCount = region.layerCount;
        copy.imageOffset = vk::Offset3D{static_cast<std::int32_t>(region.imageOffset.x),
                                        static_cast<std::int32_t>(region.imageOffset.y), 0};
        copy.imageExtent = vk::Extent3D{region.imageExtent.width, region.imageExtent.height, 1};

        commandBuffer_.copyBufferToImage(toVkHandle<vk::Buffer>(source), toVkHandle<vk::Image>(destination),
                                         toVulkan(rhi::ImageLayout::TransferDstOptimal), 1, &copy);
    }

    void copyImageToBuffer(const rhi::Image& source, const rhi::BufferImageCopy& region,
                           const rhi::Buffer& destination) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 image-to-buffer copy를 기록하려 했다.");
        NXT_ASSERT_MSG(source.valid(), "유효하지 않은 source image에서 캡처하려 했다.");
        NXT_ASSERT_MSG(destination.valid(), "유효하지 않은 destination buffer로 캡처하려 했다.");
        NXT_ASSERT_MSG((region.bufferOffset % 4) == 0, "image-to-buffer copy의 offset은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((region.imageExtent.width > 0) && (region.imageExtent.height > 0),
                       "image-to-buffer copy의 크기가 0이다.");
        NXT_ASSERT_MSG(region.layerCount > 0, "image-to-buffer copy의 레이어 범위가 0이다.");

        vk::BufferImageCopy copy{};
        copy.bufferOffset = region.bufferOffset;
        copy.bufferRowLength = region.bufferRowLength;
        copy.bufferImageHeight = region.bufferImageHeight;
        copy.imageSubresource.aspectMask = vk::ImageAspectFlagBits::eColor;
        copy.imageSubresource.mipLevel = region.mipLevel;
        copy.imageSubresource.baseArrayLayer = region.baseArrayLayer;
        copy.imageSubresource.layerCount = region.layerCount;
        copy.imageOffset = vk::Offset3D{static_cast<std::int32_t>(region.imageOffset.x),
                                        static_cast<std::int32_t>(region.imageOffset.y), 0};
        copy.imageExtent = vk::Extent3D{region.imageExtent.width, region.imageExtent.height, 1};

        commandBuffer_.copyImageToBuffer(toVkHandle<vk::Image>(source), toVulkan(rhi::ImageLayout::TransferSrcOptimal),
                                         toVkHandle<vk::Buffer>(destination), 1, &copy);
    }

    void imageBarrier(const rhi::Image& image, const rhi::ImageBarrier& barrier) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 image barrier를 기록하려 했다.");
        NXT_ASSERT_MSG(image.valid(), "유효하지 않은 image에 barrier를 기록하려 했다.");
        NXT_ASSERT_MSG(barrier.mipLevelCount > 0, "밉 범위가 0인 image barrier를 기록하려 했다.");
        NXT_ASSERT_MSG(barrier.layerCount > 0, "레이어 범위가 0인 image barrier를 기록하려 했다.");

        vk::ImageMemoryBarrier vkBarrier = {};
        vkBarrier.oldLayout = toVulkan(barrier.oldLayout);
        vkBarrier.newLayout = toVulkan(barrier.newLayout);
        vkBarrier.srcQueueFamilyIndex = vk::QueueFamilyIgnored;
        vkBarrier.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
        vkBarrier.image = toVkHandle<vk::Image>(image);
        vkBarrier.subresourceRange.aspectMask = toVulkan(barrier.aspect);
        vkBarrier.subresourceRange.baseMipLevel = barrier.baseMipLevel;
        vkBarrier.subresourceRange.levelCount = barrier.mipLevelCount;
        vkBarrier.subresourceRange.baseArrayLayer = barrier.baseArrayLayer;
        vkBarrier.subresourceRange.layerCount = barrier.layerCount;
        vkBarrier.srcAccessMask = toVulkan(barrier.sourceAccess);
        vkBarrier.dstAccessMask = toVulkan(barrier.destinationAccess);

        commandBuffer_.pipelineBarrier(toVulkan(barrier.sourceStage), toVulkan(barrier.destinationStage),
                                       vk::DependencyFlags{}, 0, nullptr, 0, nullptr, 1, &vkBarrier);
    }

    void blitImage(const rhi::ImageBlit& blit) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 image blit을 기록하려 했다.");
        NXT_ASSERT_MSG(blit.source.valid(), "유효하지 않은 source image를 blit하려 했다.");
        NXT_ASSERT_MSG(blit.destination.valid(), "유효하지 않은 destination image로 blit하려 했다.");
        NXT_ASSERT_MSG((blit.sourceExtent.width > 0) && (blit.sourceExtent.height), "blit source 크기가 0이다.");
        NXT_ASSERT_MSG((blit.destinationExtent.width > 0) && (blit.destinationExtent.height),
                       "blit destination 크기가 0이다.");

        vk::ImageBlit region{};
        region.srcSubresource.aspectMask = vk::ImageAspectFlagBits::eColor;
        region.srcSubresource.mipLevel = blit.sourceMipLevel;
        region.srcSubresource.baseArrayLayer = 0;
        region.srcSubresource.layerCount = 1;
        region.srcOffsets[0] = vk::Offset3D{0, 0, 0};
        region.srcOffsets[1] = vk::Offset3D{static_cast<std::int32_t>(blit.sourceExtent.width),
                                            static_cast<std::int32_t>(blit.sourceExtent.height), 1};

        region.dstSubresource.aspectMask = vk::ImageAspectFlagBits::eColor;
        region.dstSubresource.mipLevel = blit.destinationMipLevel;
        region.dstSubresource.baseArrayLayer = 0;
        region.dstSubresource.layerCount = 1;
        region.dstOffsets[0] = vk::Offset3D{0, 0, 0};
        region.dstOffsets[1] = vk::Offset3D{static_cast<std::int32_t>(blit.destinationExtent.width),
                                            static_cast<std::int32_t>(blit.destinationExtent.height), 1};

        commandBuffer_.blitImage(toVkHandle<vk::Image>(blit.source), toVulkan(blit.sourceLayout),
                                 toVkHandle<vk::Image>(blit.destination), toVulkan(blit.destinationLayout), 1, &region,
                                 vk::Filter::eLinear);
    }

    void copyImage(const rhi::ImageCopy& copy) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 image copy를 기록하려 했다.");
        NXT_ASSERT_MSG(copy.source.valid(), "유효하지 않은 source image를 복사하려 했다.");
        NXT_ASSERT_MSG(copy.destination.valid(), "유효하지 않은 destination image로 복사하려 했다.");
        NXT_ASSERT_MSG((copy.extent.width > 0) && (copy.extent.height > 0), "image copy 크기가 0이다.");

        vk::ImageCopy region{};
        region.srcSubresource.aspectMask = vk::ImageAspectFlagBits::eColor;
        region.srcSubresource.mipLevel = copy.sourceMipLevel;
        region.srcSubresource.baseArrayLayer = 0;
        region.srcSubresource.layerCount = 1;
        region.srcOffset = vk::Offset3D{0, 0, 0};

        region.dstSubresource.aspectMask = vk::ImageAspectFlagBits::eColor;
        region.dstSubresource.mipLevel = copy.destinationMipLevel;
        region.dstSubresource.baseArrayLayer = 0;
        region.dstSubresource.layerCount = 1;
        region.dstOffset = vk::Offset3D{0, 0, 0};

        region.extent = vk::Extent3D{copy.extent.width, copy.extent.height, 1};

        commandBuffer_.copyImage(toVkHandle<vk::Image>(copy.source), toVulkan(copy.sourceLayout),
                                 toVkHandle<vk::Image>(copy.destination), toVulkan(copy.destinationLayout), 1, &region);
    }

    void setIndexBuffer(const rhi::Buffer& buffer, std::uint64_t offset, rhi::IndexType type) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 index buffer를 묶으려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 index buffer를 묶으려 했다.");

        const std::uint64_t alignment = (type == rhi::IndexType::U32) ? 4 : 2;
        NXT_ASSERT_MSG((offset % alignment) == 0, "index buffer offset이 원소 크기에 맞지 않는다.");

        commandBuffer_.bindIndexBuffer(toVkHandle<vk::Buffer>(buffer), offset, toVulkan(type));
    }

    void pushConstants(rhi::ShaderStage stage, std::span<const std::byte> data, std::uint32_t offset) override {
        NXT_ASSERT_MSG(!data.empty(), "빈 push constant를 쓰려 했다.");

        const bool graphics = (boundPipelineKind_ == PipelineKind::Graphics) && passActive_ && boundPipeline_.valid();
        const bool compute =
            (boundPipelineKind_ == PipelineKind::Compute) && !passActive_ && boundComputePipeline_.valid();
        NXT_ASSERT_MSG(graphics || compute, "pipeline을 묶기 전에 push constant를 쓰려 했다.");

        const vk::PipelineLayout layout = graphics ? device_.pipelineLayout(boundPipeline_.value())
                                                   : device_.pipelineLayout(boundComputePipeline_.value());
        NXT_ASSERT_MSG(static_cast<bool>(layout), "pipeline layout을 찾지 못했다.");

        commandBuffer_.pushConstants(layout, toVulkan(stage), offset, static_cast<std::uint32_t>(data.size()),
                                     data.data());
    }

    void resetQueryPool(const rhi::QueryPool& pool, std::uint32_t firstQuery, std::uint32_t queryCount) override {
        NXT_ASSERT_MSG(pool.valid(), "유효하지 않은 query pool을 되돌리려 했다.");
        NXT_ASSERT_MSG(queryCount > 0, "query를 0개 되돌리려 했다.");

        commandBuffer_.resetQueryPool(toVkHandle<vk::QueryPool>(pool), firstQuery, queryCount);
    }

    void writeTimestamp(const rhi::QueryPool& pool, std::uint32_t query) override {
        NXT_ASSERT_MSG(pool.valid(), "유효하지 않은 query pool에 timestamp를 쓰려 했다.");

        // AllCommands는 그 시점까지 기록된 명령이 모두 끝난 뒤에 찍히고, queue family의
        // timestampValidBits와 무관하게 스펙에서 항상 허용된다. 프레임 루프는 render
        // pass 기록 전후에 부르므로 그 구간이 GPU 실행 시간이 된다.
        commandBuffer_.writeTimestamp(vk::PipelineStageFlagBits::eAllCommands, toVkHandle<vk::QueryPool>(pool), query);
    }

    void draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t firstVertex,
              std::uint32_t firstInstance) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 draw를 기록하려 했다.");
        NXT_ASSERT_MSG(vertexCount > 0, "정점 0개를 그리려 했다.");

        commandBuffer_.draw(vertexCount, instanceCount, firstVertex, firstInstance);
    }

    void drawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount, std::uint32_t firstIndex,
                     std::int32_t vertexOffset, std::uint32_t firstInstance) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 indexed draw를 기록하려 했다.");
        NXT_ASSERT_MSG(indexCount > 0, "인덱스 0개를 그리려 했다.");

        commandBuffer_.drawIndexed(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
    }

    void drawIndirect(const rhi::Buffer& buffer, std::uint64_t offset, std::uint32_t drawCount,
                      std::uint32_t stride) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 drawIndirect를 기록하려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 간접 버퍼를 넘겼다.");
        NXT_ASSERT_MSG(drawCount > 0, "간접 draw 수가 0이다.");
        NXT_ASSERT_MSG((offset % 4) == 0, "간접 draw 오프셋은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((stride % 4) == 0, "간접 draw stride는 4바이트 배수여야 한다.");

        commandBuffer_.drawIndirect(toVkHandle<vk::Buffer>(buffer), offset, drawCount, stride);
    }

    void drawIndexedIndirect(const rhi::Buffer& buffer, std::uint64_t offset, std::uint32_t drawCount,
                             std::uint32_t stride) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 drawIndexedIndirect를 기록하려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 인덱스 간접 버퍼를 넘겼다.");
        NXT_ASSERT_MSG(drawCount > 0, "인덱스 간접 draw 수가 0이다.");
        NXT_ASSERT_MSG((offset % 4) == 0, "인덱스 간접 draw 오프셋은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((stride % 4) == 0, "인덱스 간접 draw stride는 4바이트 배수여야 한다.");

        commandBuffer_.drawIndexedIndirect(toVkHandle<vk::Buffer>(buffer), offset, drawCount, stride);
    }

    void drawIndirectCount(const rhi::Buffer& buffer, std::uint64_t offset, const rhi::Buffer& countBuffer,
                           std::uint64_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 drawIndirectCount를 기록하려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 간접 버퍼를 넘겼다.");
        NXT_ASSERT_MSG(countBuffer.valid(), "유효하지 않은 count 버퍼를 넘겼다.");
        NXT_ASSERT_MSG(maxDrawCount > 0, "간접 draw 최대 수가 0이다.");
        NXT_ASSERT_MSG((offset % 4) == 0, "간접 draw 오프셋은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((countOffset % 4) == 0, "간접 count 오프셋은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((stride % 4) == 0, "간접 draw stride는 4바이트 배수여야 한다.");

        commandBuffer_.drawIndirectCount(toVkHandle<vk::Buffer>(buffer), offset, toVkHandle<vk::Buffer>(countBuffer),
                                         countOffset, maxDrawCount, stride);
    }

    void drawIndexedIndirectCount(const rhi::Buffer& buffer, std::uint64_t offset, const rhi::Buffer& countBuffer,
                                  std::uint64_t countOffset, std::uint32_t maxDrawCount,
                                  std::uint32_t stride) override {
        NXT_ASSERT_MSG(passActive_, "render pass 밖에서 drawIndexedIndirectCount를 기록하려 했다.");
        NXT_ASSERT_MSG(buffer.valid(), "유효하지 않은 간접 버퍼를 넘겼다.");
        NXT_ASSERT_MSG(countBuffer.valid(), "유효하지 않은 count 버퍼를 넘겼다.");
        NXT_ASSERT_MSG(maxDrawCount > 0, "간접 draw 최대 수가 0이다.");
        NXT_ASSERT_MSG((offset % 4) == 0, "간접 draw 오프셋은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((countOffset % 4) == 0, "간접 count 오프셋은 4바이트 배수여야 한다.");
        NXT_ASSERT_MSG((stride % 4) == 0, "간접 draw stride는 4바이트 배수여야 한다.");

        commandBuffer_.drawIndexedIndirectCount(toVkHandle<vk::Buffer>(buffer), offset,
                                                toVkHandle<vk::Buffer>(countBuffer), countOffset, maxDrawCount, stride);
    }

    void dispatch(std::uint32_t groupCountX, std::uint32_t groupCountY, std::uint32_t groupCountZ) override {
        NXT_ASSERT_MSG(!passActive_, "render pass 안에서 dispatch를 기록하려 했다.");
        NXT_ASSERT_MSG((boundPipelineKind_ == PipelineKind::Compute) && boundComputePipeline_.valid(),
                       "compute pipeline을 묶기 전에 dispatch를 기록하려 했다.");
        NXT_ASSERT_MSG((groupCountX > 0) && (groupCountY > 0) && (groupCountZ > 0), "dispatch group 수가 0이다.");

        commandBuffer_.dispatch(groupCountX, groupCountY, groupCountZ);
    }

private:
    /// @brief 마지막으로 묶은 pipeline의 종류이다. bind·push constant의 layout 해석을 가른다.
    enum class PipelineKind : std::uint8_t {
        None,
        Graphics,
        Compute,
    };

    /// @brief command buffer를 만든 디바이스. 이 객체보다 오래 산다.
    const VulkanDevice& device_;

    /// @brief 기록할 대상이다. 소유하지 않는다.
    vk::CommandBuffer commandBuffer_{};

    /// @brief 이 encoder가 만든 render pass 캐시이다. 소멸자에서 파괴한다.
    std::map<RenderPassKey, vk::RenderPass> renderPassCache_;

    /// @brief 이 encoder가 만든 framebuffer 캐시이다. 소멸자에서 파괴한다.
    std::map<FramebufferKey, vk::Framebuffer> framebufferCache_;

    /// @brief beginRenderPass()와 endRenderPass()가 짝을 이루는지 확인한다.
    bool passActive_ = false;

    /// @brief 마지막으로 묶은 graphics pipeline이다. push constant의 layout을 찾는 데 쓴다.
    rhi::GraphicsPipeline boundPipeline_{};

    /// @brief 마지막으로 묶은 compute pipeline이다. push constant의 layout을 찾는 데 쓴다.
    rhi::ComputePipeline boundComputePipeline_{};

    /// @brief 지금 묶여 있는 pipeline 종류이다. render pass와 compute 상태가 섞이지 않게 가른다.
    PipelineKind boundPipelineKind_ = PipelineKind::None;
};

} // namespace

} // namespace nxt::graphics::vulkan

namespace nxt::graphics::rhi {

CommandBuffer createCommandBuffer(const Device& device) {
    return createCommandBuffer(device, QueueRole::Graphics);
}

CommandBuffer createCommandBuffer(const Device& device, QueueRole queueRole) {
    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);

    vk::CommandBufferAllocateInfo allocateInfo{};
    allocateInfo.commandPool = vulkanDevice.commandPool(queueRole);
    allocateInfo.level = vk::CommandBufferLevel::ePrimary;
    allocateInfo.commandBufferCount = 1;

    const auto allocated = vulkanDevice.device().allocateCommandBuffers(allocateInfo);
    VK_CHECK(allocated.result);
    NXT_ASSERT_MSG(allocated.value.size() == 1, "command buffer를 하나 요청했는데 다른 수가 돌아왔다.");

    const CommandBuffer commandBuffer = vulkan::fromVkHandle<CommandBufferTag>(allocated.value.front());
    NXT_LOG_DEBUG(Graphics, Vulkan, "command buffer created: commandBuffer={:#x}", commandBuffer.value());
    return commandBuffer;
}

void destroyCommandBuffer(const Device& device, const CommandBuffer& commandBuffer) {
    destroyCommandBuffer(device, commandBuffer, QueueRole::Graphics);
}

void destroyCommandBuffer(const Device& device, const CommandBuffer& commandBuffer, QueueRole queueRole) {
    NXT_ASSERT_MSG(commandBuffer.valid(), "유효하지 않은 command buffer를 해제하려 했다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);
    vulkanDevice.device().freeCommandBuffers(vulkanDevice.commandPool(queueRole),
                                             vulkan::toVkHandle<vk::CommandBuffer>(commandBuffer));
    NXT_LOG_DEBUG(Graphics, Vulkan, "command buffer destroyed: commandBuffer={:#x}", commandBuffer.value());
}

void beginCommandBuffer(const Device& device, const CommandBuffer& commandBuffer) {
    (void)device; // vkBeginCommandBuffer는 커맨드 버퍼만 받는다. 시그니처는 A5 규칙대로 둔다.
    NXT_ASSERT_MSG(commandBuffer.valid(), "유효하지 않은 command buffer의 기록을 시작하려 했다.");

    const vk::CommandBuffer vkCommandBuffer = vulkan::toVkHandle<vk::CommandBuffer>(commandBuffer);

    // 매 프레임 같은 버퍼를 다시 기록하므로 먼저 되돌린다 (frame.md §5). 디바이스의
    // pool이 eResetCommandBuffer로 만들어져 있어 버퍼 단위 reset이 허용된다.
    VK_CHECK(vkCommandBuffer.reset());

    vk::CommandBufferBeginInfo beginInfo{};
    beginInfo.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit;
    VK_CHECK(vkCommandBuffer.begin(beginInfo));
}

void endCommandBuffer(const Device& device, const CommandBuffer& commandBuffer) {
    (void)device; // end도 커맨드 버퍼만 받는다. start와 같은 이유로 시그니처만 맞춘다.
    NXT_ASSERT_MSG(commandBuffer.valid(), "유효하지 않은 command buffer의 기록을 닫으려 했다.");

    const vk::CommandBuffer vkCommandBuffer = vulkan::toVkHandle<vk::CommandBuffer>(commandBuffer);
    VK_CHECK(vkCommandBuffer.end());
}

std::unique_ptr<CommandEncoder> CommandEncoder::create(const Device& device, const CommandBuffer& commandBuffer) {
    NXT_ASSERT_MSG(commandBuffer.valid(), "유효하지 않은 command buffer로 encoder를 만들려 했다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);
    const vk::CommandBuffer vkCommandBuffer = vulkan::toVkHandle<vk::CommandBuffer>(commandBuffer);

    // make_unique는 private 생성자를 못 부른다. 여기서만 new를 쓴다 (VulkanSwapchain과 같은 이유).
    return std::unique_ptr<CommandEncoder>(new vulkan::VulkanCommandEncoder(vulkanDevice, vkCommandBuffer));
}

void submit(const Device& device, const CommandBuffer& commandBuffer, const SubmitDesc& desc) {
    NXT_ASSERT_MSG(commandBuffer.valid(), "유효하지 않은 command buffer를 제출하려 했다.");
    NXT_ASSERT_MSG(desc.waitSemaphore.valid(), "제출에 기다릴 semaphore가 없다.");
    NXT_ASSERT_MSG(desc.signalSemaphore.valid(), "제출이 신호할 semaphore가 없다.");
    NXT_ASSERT_MSG(desc.fence.valid(), "제출이 신호할 fence가 없다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);

    const vk::CommandBuffer vkCommandBuffer = vulkan::toVkHandle<vk::CommandBuffer>(commandBuffer);
    const vk::Semaphore wait = vulkan::toVkHandle<vk::Semaphore>(desc.waitSemaphore);
    const vk::Semaphore signal = vulkan::toVkHandle<vk::Semaphore>(desc.signalSemaphore);
    const vk::Fence fence = vulkan::toVkHandle<vk::Fence>(desc.fence);

    // acquire semaphore는 색 부착물에 쓰기 시작하기 전에만 기다리면 된다. 그래서
    // 기다리는 지점을 ColorAttachmentOutput으로 둔다 (frame.md §8의 hand-off barrier).
    // 4-A4의 카피 패스는 swapchain 이미지에 transfer로 쓰므로 Transfer 단계도 함께
    // 기다린다. Transfer를 빼면 acquire보다 blit이 먼저 시작될 수 있다.
    // 5-C1: compute/transfer 역할은 각자의 파이프라인 단계에서 기다린다.
    vk::PipelineStageFlags waitStage =
        vk::PipelineStageFlagBits::eColorAttachmentOutput | vk::PipelineStageFlagBits::eTransfer;
    switch (desc.queueRole) {
        case QueueRole::Compute:
            waitStage = vk::PipelineStageFlags{vk::PipelineStageFlagBits::eComputeShader};
            break;
        case QueueRole::Transfer:
            waitStage = vk::PipelineStageFlags{vk::PipelineStageFlagBits::eTransfer};
            break;
        case QueueRole::Graphics:
        default:
            break;
    }

    std::array<vk::Semaphore, 3> waitSemaphores{};
    std::array<vk::PipelineStageFlags, 3> waitStages{};
    std::uint32_t waitCount = 0;
    waitSemaphores[waitCount] = wait;
    waitStages[waitCount] = waitStage;
    ++waitCount;

    // 5-C2: 업로드 큐가 신호한 semaphore도 추가로 기다린다. 업로드 결과를 쓰는
    // 명령은 vertex/index/transfer/fragment/compute 등 어느 단계든 될 수 있어
    // 그래픽스 제출에서는 AllCommands에서 기다린다.
    if (desc.uploadWaitSemaphore.valid()) {
        waitSemaphores[waitCount] = vulkan::toVkHandle<vk::Semaphore>(desc.uploadWaitSemaphore);
        waitStages[waitCount] = vk::PipelineStageFlags{vk::PipelineStageFlagBits::eAllCommands};
        ++waitCount;
    }

    // 5-C3: compute 제출이 신호한 semaphore를 기다린다. compute command buffer의
    // 배리어·dispatch 완료 전에 그래픽스 명령이 시작하지 않도록 AllCommands에서 기다린다.
    if (desc.computeWaitSemaphore.valid()) {
        waitSemaphores[waitCount] = vulkan::toVkHandle<vk::Semaphore>(desc.computeWaitSemaphore);
        waitStages[waitCount] = vk::PipelineStageFlags{vk::PipelineStageFlagBits::eAllCommands};
        ++waitCount;
    }

    vk::SubmitInfo submitInfo{};
    submitInfo.waitSemaphoreCount = waitCount;
    submitInfo.pWaitSemaphores = waitSemaphores.data();
    submitInfo.pWaitDstStageMask = waitStages.data();
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &vkCommandBuffer;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &signal;

    const vk::Queue queue = vulkan::toVkHandle<vk::Queue>(vulkanDevice.queue(desc.queueRole));

    // Hpp의 편의 오버로드는 실패를 assert로만 남긴다. VULKAN_HPP_NO_EXCEPTIONS에서
    // Release에 사라지므로 반환된 Result를 여기서 검사한다 (rhi.md §7).
    VK_CHECK(queue.submit(submitInfo, fence));
}

void submit(const Device& device, const CommandBuffer& commandBuffer, const Fence& fence) {
    submit(device, commandBuffer, fence, QueueRole::Graphics);
}

void submit(const Device& device, const CommandBuffer& commandBuffer, const Fence& fence, QueueRole queueRole) {
    submit(device, commandBuffer, fence, queueRole, Semaphore{});
}

void submit(const Device& device, const CommandBuffer& commandBuffer, const Fence& fence, QueueRole queueRole,
            const Semaphore& signalSemaphore) {
    NXT_ASSERT_MSG(commandBuffer.valid(), "유효하지 않은 command buffer를 제출하려 했다.");
    NXT_ASSERT_MSG(fence.valid(), "제출이 신호할 fence가 없다.");

    const vulkan::VulkanDevice& vulkanDevice = vulkan::toVulkanDevice(device);

    const vk::CommandBuffer vkCommandBuffer = vulkan::toVkHandle<vk::CommandBuffer>(commandBuffer);
    const vk::Fence vkFence = vulkan::toVkHandle<vk::Fence>(fence);

    vk::SubmitInfo submitInfo{};
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &vkCommandBuffer;

    vk::Semaphore vkSignal{};
    if (signalSemaphore.valid()) {
        vkSignal = vulkan::toVkHandle<vk::Semaphore>(signalSemaphore);
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &vkSignal;
    }

    const vk::Queue queue = vulkan::toVkHandle<vk::Queue>(vulkanDevice.queue(queueRole));
    VK_CHECK(queue.submit(submitInfo, vkFence));
}

} // namespace nxt::graphics::rhi
