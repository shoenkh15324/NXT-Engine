#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 후처리 패스 생성 설정이다.
struct PostProcessPassDesc {
    bool enabled{false};
    float exposure{1.0f};
    rhi::Format colorFormat{rhi::Format::Undefined}; // 최종 swapchain 색 형식
    rhi::Format depthFormat{rhi::Format::Undefined};
    std::span<const std::uint32_t> vertexShader;
    std::span<const std::uint32_t> bloomExtractFragmentShader;
    std::span<const std::uint32_t> bloomBlurFragmentShader;
    std::span<const std::uint32_t> tonemapFragmentShader;
};

/**
 * @brief HDR bloom·tonemap 후처리 패스의 영구 자원과 전환 기록을 소유한다 (5-D4).
 *
 * HDR 씬·bloom 중간 텍스처는 Renderer가 그래프 transient 자원으로 만들고,
 * 이 객체는 그 뷰를 frame slot별 descriptor set에 갱신해 fullscreen draw를 기록한다.
 */
class PostProcessPass final {
public:
    PostProcessPass(const rhi::Device& device, const PostProcessPassDesc& desc);
    ~PostProcessPass();

    PostProcessPass(const PostProcessPass&) = delete;
    PostProcessPass& operator=(const PostProcessPass&) = delete;
    PostProcessPass(PostProcessPass&&) = delete;
    PostProcessPass& operator=(PostProcessPass&&) = delete;

    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    [[nodiscard]]
    float exposure() const noexcept {
        return exposure_;
    }

    [[nodiscard]]
    std::size_t declareBloomExtract(RenderGraph& graph, ResourceRef source, ResourceRef destination,
                                    PassCallback callback) const;

    [[nodiscard]]
    std::size_t declareBloomBlur(RenderGraph& graph, ResourceRef source, ResourceRef destination, bool horizontal,
                                 PassCallback callback) const;

    [[nodiscard]]
    std::size_t declareTonemap(RenderGraph& graph, ResourceRef hdrSource, ResourceRef bloomSource,
                               ResourceRef destination, PassCallback callback) const;

    void recordBloomExtract(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, std::uint32_t frameIndex,
                            rhi::ImageView source) const;

    void recordBloomBlur(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, std::uint32_t frameIndex,
                         rhi::ImageView source, bool horizontal) const;

    void recordTonemap(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, std::uint32_t frameIndex,
                       rhi::ImageView hdrSource, rhi::ImageView bloomSource) const;

    /// @brief 후처리 transient 버퍼(hdrScene + bloom 3장)의 예상 GPU 바이트 수이다 (5-D5).
    [[nodiscard]]
    static std::uint64_t transientMemoryBytes(rhi::Extent2D extent) noexcept;

    /// @brief 파이프라인·descriptor·sampler를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    [[nodiscard]]
    rhi::GraphicsPipeline makePipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                       rhi::Format colorFormat, const rhi::DescriptorSetLayout& setLayout) const;

    [[nodiscard]]
    static constexpr std::size_t slotForFrame(std::uint32_t frameIndex) noexcept {
        return static_cast<std::size_t>(frameIndex) % kFrameUniformSlots;
    }

    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};
    float exposure_{1.0f};
    rhi::Format colorFormat_{rhi::Format::Undefined};
    rhi::Format depthFormat_{rhi::Format::Undefined};

    rhi::DescriptorSetLayout singleLayout_{};
    rhi::DescriptorSetLayout dualLayout_{};
    rhi::DescriptorPool pool_{};
    std::array<rhi::DescriptorSet, kFrameUniformSlots> extractSets_{};
    std::array<rhi::DescriptorSet, kFrameUniformSlots> blurHSets_{};
    std::array<rhi::DescriptorSet, kFrameUniformSlots> blurVSets_{};
    std::array<rhi::DescriptorSet, kFrameUniformSlots> tonemapSets_{};

    rhi::GraphicsPipeline extractPipeline_{};
    rhi::GraphicsPipeline blurPipeline_{};
    rhi::GraphicsPipeline tonemapPipeline_{};
    rhi::Sampler sampler_{};
};

} // namespace nxt::renderer
