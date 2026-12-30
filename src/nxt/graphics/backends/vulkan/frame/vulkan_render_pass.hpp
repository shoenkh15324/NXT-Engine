#pragma once

#include <cstdint>
#include <nxt/graphics/backends/vulkan/common/vulkan_types.hpp>
#include <nxt/graphics/rhi/frame/command_buffer.hpp>

namespace nxt::graphics::vulkan::detail {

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

/// @brief framebuffer 캐시 키이다. render pass와 view 조합, 크기로 묶인다.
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

/// @brief 색·깊이 부착물과 load/store op으로 render pass를 만든다.
[[nodiscard]]
vk::RenderPass createRenderPass(vk::Device device, const rhi::RenderPassDesc& desc);

/// @brief 색·깊이 부착물 view를 붙인 framebuffer를 만든다.
[[nodiscard]]
vk::Framebuffer createFramebuffer(vk::Device device, vk::RenderPass renderPass, vk::ImageView color,
                                  vk::ImageView depth, const rhi::Extent2D& extent, bool hasColor);

} // namespace nxt::graphics::vulkan::detail
