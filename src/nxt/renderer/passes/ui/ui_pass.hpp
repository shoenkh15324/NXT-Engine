#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <nxt/ui/ui_backend.hpp>
#include <nxt/ui/ui_types.hpp>
#include <optional>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

struct UiPassDesc {
    bool enabled{false};
    rhi::Format colorFormat{rhi::Format::Undefined};
    rhi::Format depthFormat{rhi::Format::Undefined};
    std::span<const std::uint32_t> vertexShader;
    std::span<const std::uint32_t> fragmentShader;
};

/// @brief 중립 UiDrawData를 소비하는 알파 블렌딩 UI 패스이다.
class UiPass final {
public:
    UiPass(const rhi::Device& device, const UiPassDesc& desc);
    ~UiPass();

    UiPass(const UiPass&) = delete;
    UiPass& operator=(const UiPass&) = delete;

    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 폰트 아틀라스를 기존 texture upload 경로로 올린다.
    [[nodiscard]]
    bool setFontAtlas(const ui::UiFontAtlas& atlas);

    /**
     * @brief UI draw 데이터를 그린다.
     *
     * 현재 render pass 안에서 호출하지 않고, 자체 begin/endRenderPass를 기록한다.
     * target.colorLoadOp는 Load여야 하며 colorFinalLayout은 호출자가 정한다.
     */
    void record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, std::uint32_t frameIndex,
                const ui::UiDrawData& drawData);

    /// @brief 파이프라인·descriptor·버퍼를 해제한다. device.waitIdle() 뒤에 부른다.
    void destroy() noexcept;

private:
    struct GeometrySlot {
        rhi::BufferAllocation vertices{};
        rhi::BufferAllocation indices{};
        void* vertexMapped{nullptr};
        void* indexMapped{nullptr};
        std::uint32_t vertexCapacity{};
        std::uint32_t indexCapacity{};
    };

    [[nodiscard]]
    static constexpr std::size_t slotForFrame(std::uint32_t frameIndex) noexcept {
        return static_cast<std::size_t>(frameIndex) % kFrameUniformSlots;
    }

    void ensureGeometrySlot(GeometrySlot& slot, std::size_t vertexCount, std::size_t indexCount);
    void destroyGeometrySlot(GeometrySlot& slot) noexcept;

    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};
    rhi::Format colorFormat_{rhi::Format::Undefined};
    rhi::Format depthFormat_{rhi::Format::Undefined};

    rhi::DescriptorSetLayout descriptorLayout_{};
    rhi::DescriptorPool descriptorPool_{};
    rhi::Sampler sampler_{};
    rhi::GraphicsPipeline pipeline_{};

    std::unique_ptr<TextureUploader> textureUploader_;
    std::optional<GpuTexture> fontAtlas_{};
    std::array<GeometrySlot, kFrameUniformSlots> slots_{};
};

} // namespace nxt::renderer
