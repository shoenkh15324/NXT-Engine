#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief compute 패스의 출력·descriptor·pipeline을 소유한다 (5-C3).
 *
 * 1x1 RGBA32F post-process gain 이미지를 만들고 compute shader로 중립 값 1.0을 기록한다.
 * ScenePass는 set 3 binding 0에서 이 이미지를 샘플링한다. 값이 중립이므로 기본 출력은
 * 유지되지만 compute → 그래픽스 main 패스의 실제 리소스 의존성과 배리어가 생긴다.
 */
class ComputePass final {
public:
    ComputePass(const rhi::Device& device, std::span<const std::uint32_t> computeShader);
    ~ComputePass();

    ComputePass(const ComputePass&) = delete;
    ComputePass& operator=(const ComputePass&) = delete;
    ComputePass(ComputePass&&) = delete;
    ComputePass& operator=(ComputePass&&) = delete;

    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    [[nodiscard]]
    rhi::Format outputFormat() const noexcept {
        return rhi::Format::R32G32B32A32Sfloat;
    }

    [[nodiscard]]
    static std::size_t slotForFrame(std::uint32_t frameIndex) noexcept {
        return static_cast<std::size_t>(frameIndex) % kFrameUniformSlots;
    }

    [[nodiscard]]
    rhi::Image outputImage(std::uint32_t frameIndex) const noexcept {
        return outputAllocations_[slotForFrame(frameIndex)].image;
    }

    [[nodiscard]]
    rhi::ImageView outputView(std::uint32_t frameIndex) const noexcept {
        return outputViews_[slotForFrame(frameIndex)];
    }

    /// @brief ScenePass가 pipeline layout set 3에 쓰는 sampled image descriptor layout.
    [[nodiscard]]
    const rhi::DescriptorSetLayout& sampledLayout() const noexcept {
        return sampledLayout_;
    }

    /// @brief ScenePass가 set 3에 bind하는 프레임 슬롯 descriptor set.
    [[nodiscard]]
    rhi::DescriptorSet sampledSet(std::uint32_t frameIndex) const noexcept {
        return sampledSets_[slotForFrame(frameIndex)];
    }

    /// @brief RenderGraph에 compute 도메인 패스를 선언한다.
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef output, PassCallback callback) const;

    /// @brief compute command encoder에 프레임 슬롯의 dispatch를 기록한다.
    void record(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const;

    /// @brief pipeline·descriptor·image를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    void initializeOutput();

    const rhi::Device& device_;
    bool enabled_{false};
    bool destroyed_{false};
    rhi::Shader shader_{};
    rhi::DescriptorSetLayout storageLayout_{};
    rhi::DescriptorPool storagePool_{};
    std::array<rhi::DescriptorSet, kFrameUniformSlots> storageSets_{};
    rhi::DescriptorSetLayout sampledLayout_{};
    rhi::DescriptorPool sampledPool_{};
    std::array<rhi::DescriptorSet, kFrameUniformSlots> sampledSets_{};
    rhi::ComputePipeline pipeline_{};
    std::array<rhi::ImageAllocation, kFrameUniformSlots> outputAllocations_{};
    std::array<rhi::ImageView, kFrameUniformSlots> outputViews_{};
    rhi::Sampler sampler_{};
};

} // namespace nxt::renderer
