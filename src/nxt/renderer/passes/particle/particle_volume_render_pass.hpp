#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/passes/particle/particle_volume_pass.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 소비 그래픽스 패스의 descriptor set 번호이다.
inline constexpr std::uint32_t kParticleVolumeRenderSet = 0u;

/// @brief 소비 그래픽스 패스가 읽는 입자 위치 storage buffer binding 번호이다.
inline constexpr std::uint32_t kParticleRenderPositionBinding = 0u;

/// @brief 소비 그래픽스 패스가 읽는 볼륨 밀도 sampled image binding 번호이다.
inline constexpr std::uint32_t kParticleRenderDensityBinding = 1u;

/// @brief 소비 그래픽스 패스가 입자 하나를 그리는 데 쓰는 정점 수이다 (6-A3).
inline constexpr std::uint32_t kParticleRenderVerticesPerParticle = 6u;

/// @brief 소비 그래픽스 패스가 입자 하나를 그리는 사각형의 한 변(픽셀)이다 (6-A3).
inline constexpr float kParticleRenderPointPixels = 3.5f;

/// @brief 입자 및 볼륨 소비 그래픽스 패스 생성 설정이다.
struct ParticleVolumeRenderPassDesc {
    /// @brief 직접 출력 색 부착물의 형식이다.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief offscreen/후처리 중간 색 부착물의 형식이다.
    rhi::Format offscreenColorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식이다.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief 입자 위치를 읽는 vertex SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 볼륨 밀도를 샘플링하는 fragment SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> fragmentShader;
};

/**
 * @brief compute가 갱신한 입자 위치와 볼륨 밀도를 그래픽스 패스에서 소비한다 (6-A2).
 *
 * 슬롯별 descriptor set 1개와 입자당 삼각형 두 개로 사각형을 그리는 파이프라인을
 * 소유한다. Vulkan의 largePoints 미지원 장치(dzn 등)에서도 점 크기를 보장하려고
 * 점 리스트 대신 빌보드 사각형을 쓴다. 위치 buffer는 vertex shader가 SSBO로 읽고,
 * 밀도 이미지는 fragment shader가 sampler2D로 읽는다.
 * 렌더 그래프에서는 particleVolumeUpdate 뒤, 씬·그리드 뒤에 선언되어 같은 프레임의
 * compute 결과를 소비한다.
 */
class ParticleVolumeRenderPass final {
public:
    ParticleVolumeRenderPass(const rhi::Device& device, const ParticleVolumeRenderPassDesc& desc,
                             const ParticleVolumePass& particles);
    ~ParticleVolumeRenderPass();

    ParticleVolumeRenderPass(const ParticleVolumeRenderPass&) = delete;
    ParticleVolumeRenderPass& operator=(const ParticleVolumeRenderPass&) = delete;
    ParticleVolumeRenderPass(ParticleVolumeRenderPass&&) = delete;
    ParticleVolumeRenderPass& operator=(ParticleVolumeRenderPass&&) = delete;

    /// @brief 패스가 완전히 생성되었는지 반환한다.
    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief RenderGraph에 그래픽스 소비 패스를 선언한다.
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                        ResourceRef volumeDensity, PassCallback callback) const;

    /// @brief frameNumber 슬롯의 입자 및 볼륨을 소비하는 render pass를 기록한다.
    void record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, std::uint64_t frameNumber) const;

    /// @brief pipeline·descriptor·sampler를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    struct ParticleRenderPushConstants {
        float halfWidthNdc{0.0f};
        float halfHeightNdc{0.0f};
    };

    static_assert(sizeof(ParticleRenderPushConstants) == 8u, "particle render push constants must be 8 bytes.");

    [[nodiscard]]
    rhi::GraphicsPipeline makePipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                       rhi::Format colorFormat) const;

    const rhi::Device& device_;
    rhi::Format depthFormat_{rhi::Format::Undefined};
    bool enabled_{false};
    bool destroyed_{false};
    std::uint32_t capacity_{0};

    std::map<rhi::Format, rhi::GraphicsPipeline> pipelines_;
    rhi::DescriptorSetLayout setLayout_{};
    rhi::DescriptorPool pool_{};
    std::array<rhi::DescriptorSet, kParticleVolumeSlots> sets_{};
    rhi::Sampler sampler_{};
};

} // namespace nxt::renderer
