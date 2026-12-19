#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/shadow/shadow_matrix.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief dzn의 D32Float clear 문제를 피하기 위한 그림자 깊이 형식이다.
inline constexpr rhi::Format kShadowMapFormat = rhi::Format::D32SFloatS8Uint;

/// @brief 그림자 맵 형식(D32S8)의 텍셀당 바이트 수이다 (4-C4).
inline constexpr std::uint64_t kShadowMapBytesPerTexel = 8;

/// @brief 그림자 맵 한 변 크기에서 예상 GPU 메모리 바이트를 계산한다 (4-C4).
[[nodiscard]]
constexpr std::uint64_t shadowMapMemoryBytes(std::uint32_t size) noexcept {
    const std::uint64_t edge = size;
    return edge * edge * kShadowMapBytesPerTexel;
}

/// @brief 그림자 패스 push constant이다 (64바이트, shadow.vert와 같은 배치).
struct alignas(16) ShadowPushConstants {
    math::Mat4 lightViewProjection{};
};

static_assert(offsetof(ShadowPushConstants, lightViewProjection) == 0);
static_assert(sizeof(ShadowPushConstants) == 64);

inline constexpr std::uint32_t kShadowPushConstantSize = static_cast<std::uint32_t>(sizeof(ShadowPushConstants));

/// @brief 그림자 깊이 비교 샘플러 설정이다.
[[nodiscard]]
constexpr rhi::SamplerDesc shadowSamplerDesc() noexcept {
    return rhi::SamplerDesc{
        .magFilter = rhi::Filter::Nearest,
        .minFilter = rhi::Filter::Nearest,
        .mipmapMode = rhi::MipmapMode::Nearest,
        .addressU = rhi::AddressMode::ClampToEdge,
        .addressV = rhi::AddressMode::ClampToEdge,
        .compareEnabled = true,
        .compareOp = rhi::CompareOp::LessOrEqual,
    };
}

/**
 * @brief 그림자 패스 생성 설정이다.
 */
struct ShadowPassDesc {
    /// @brief 그림자 패스를 켤지 여부이다. false면 자원과 파이프라인을 만들지 않는다.
    bool enabled{false};

    /// @brief 그림자 맵 한 변의 픽셀 수이다.
    std::uint32_t size{kDefaultShadowSize};

    /// @brief 그림자 버텍스 셰이더 SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 그림자 프래그먼트 셰이더 SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> fragmentShader;

    /// @brief 3×3 PCF를 켤지 여부이다 (4-C2).
    bool pcfEnabled{true};
};

/**
 * @brief 방향광 그림자 맵과 깊이 전용 패스를 소유한다 (4-C1).
 *
 * 그림자 맵은 persistent 자원으로 유지하며, 크기 변경 없이 매 프레임 같은 이미지를
 * clear·렌더링한다. 4-C2부터 깊이 부착물용 view와 별도로 깊이 측면만 가진 샘플링용
 * view를 두고, slope-scaled depth bias를 래스터라이저 상태에 넣는다.
 */
class ShadowPass {
public:
    ShadowPass(const rhi::Device& device, const ShadowPassDesc& desc);
    ~ShadowPass();

    ShadowPass(const ShadowPass&) = delete;
    ShadowPass& operator=(const ShadowPass&) = delete;
    ShadowPass(ShadowPass&&) = delete;
    ShadowPass& operator=(ShadowPass&&) = delete;

    /// @brief 그림자 자원과 파이프라인을 해제한다. device.waitIdle() 뒤에 부른다.
    void destroy() noexcept;

    /// @brief 그림자 자원·파이프라인이 활성 상태인지 반환한다.
    [[nodiscard]]
    bool valid() const noexcept {
        return enabled_ && pipeline_.valid() && view_.valid() && samplerView_.valid() && sampler_.valid();
    }

    /// @brief 그림자 맵 한 변의 픽셀 수를 반환한다.
    [[nodiscard]]
    std::uint32_t size() const noexcept {
        return size_;
    }

    /// @brief 그림자 맵이 차지하는 예상 GPU 메모리 바이트를 반환한다 (4-C4).
    [[nodiscard]]
    std::uint64_t memoryBytes() const noexcept {
        return shadowMapMemoryBytes(size_);
    }

    /// @brief 그림자 맵 이미지이다.
    [[nodiscard]]
    rhi::Image image() const noexcept {
        return image_.image;
    }

    /// @brief 그림자 맵 view이다. 깊이 부착물용이다.
    [[nodiscard]]
    rhi::ImageView view() const noexcept {
        return view_;
    }

    /// @brief 그림자 맵 view이다. 샘플링용이다(Depth 애스펙트만).
    [[nodiscard]]
    rhi::ImageView samplerView() const noexcept {
        return samplerView_;
    }

    /// @brief 그림자 비교 샘플러이다.
    [[nodiscard]]
    rhi::Sampler sampler() const noexcept {
        return sampler_;
    }

    /// @brief PCF 활성 여부이다.
    [[nodiscard]]
    bool pcfEnabled() const noexcept {
        return pcfEnabled_;
    }

    /**
     * @brief 깊이 전용 render pass를 시작해 World 공간 캐스터들을 기록한다.
     *
     * 월드 전체 AABB가 광원 절두체 안에 있으므로 카메라 프러스텀으로 컬링하지 않고
     * World 공간의 유효한 GPU 메시를 모두 기록한다.
     */
    void record(rhi::CommandEncoder& encoder, const World& world, const MeshRegistry& meshes,
                const ShadowMatrix& matrix) const;

    /**
     * @brief 그림자 패스를 그래프 노드로 선언한다 (4-C3).
     *
     * 그림자 맵을 DepthWrite로 쓴다. 본 패스가 이 자원을 Sampled로 읽으면
     * 그래프가 shadow → scene 순서와 두 패스 사이의 배리어를 만든다.
     *
     * @param[in] shadowMap 그래프에 가져온 그림자 맵 자원이다.
     * @param[in] callback  실행 때 호출할 기록 콜백이다.
     * @return 선언된 패스 인덱스이다.
     */
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef shadowMap, PassCallback callback) const;

private:
    const rhi::Device& device_;
    bool enabled_{false};
    bool pcfEnabled_{true};
    std::uint32_t size_{0};
    rhi::ImageAllocation image_{};

    /// @brief 깊이 부착물용 view이다. Depth+Stencil 측면을 포함한다.
    rhi::ImageView view_{};

    /// @brief 샘플링용 view이다. Depth 측면만 포함한다.
    rhi::ImageView samplerView_{};

    rhi::Sampler sampler_{};
    rhi::GraphicsPipeline pipeline_{};
    mutable std::size_t lastLoggedDraws_{static_cast<std::size_t>(-1)};

    /// @brief 그림자 맵 이미지·뷰·샘플러를 만든다.
    void createResources(std::uint32_t size);

    /// @brief 깊이 전용 파이프라인을 만든다.
    void createPipeline(const ShadowPassDesc& desc);
};

} // namespace nxt::renderer
