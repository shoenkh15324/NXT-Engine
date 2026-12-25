#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief offscreen 색 부착물에 쓸 형식을 고른다.
 *
 * dzn은 B8G8R8A8_SRGB 일반 이미지를 render pass 색 부착물로 쓰면 디바이스를
 * 잃는다(docs/issues/0002). swapchain이 BGRA여도 offscreen은 같은 U/SRGB
 * 성질을 유지한 RGBA를 써서 그 형식을 피한다. swapchain이 이미 RGBA면 그대로 쓴다.
 */
[[nodiscard]]
constexpr rhi::Format offscreenColorFormatFor(rhi::Format swapchainFormat) noexcept {
    switch (swapchainFormat) {
        case rhi::Format::B8G8R8A8Srgb:
            return rhi::Format::R8G8B8A8Srgb;
        case rhi::Format::B8G8R8A8Unorm:
            return rhi::Format::R8G8B8A8Unorm;
        default:
            return swapchainFormat;
    }
}

/**
 * @brief 렌더러 생성 설정이다.
 *
 * 파이프라인은 부착물의 형식을 알아야 하므로 두 형식을 받는다. 값은
 * FrameContext::colorFormat · depthFormat과 같아야 하고, 다르면 검증 레이어가
 * draw 시점에 거부한다.
 */
struct RendererDesc {
    /// @brief 색 부착물의 형식. 보통 swapchain.format()이다.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식. FrameLoop::kDepthFormat이다.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief 깊이 테스트·쓰기를 켤지 여부. false면 draw 순서가 앞뒤를 정한다.
    bool depthEnabled{false};

    /// @brief 씬 색을 transient offscreen에 그리고 카피 패스로 swapchain에 옮기는
    ///        offscreen 경로를 쓸지 여부이다 (4-A4). 호출자는 swapchain이 transfer dst를
    ///        지원할 때만 켜야 한다.
    bool offscreenEnabled{false};

    /// @brief 인스턴스 업로드 슬롯을 미리 준비할지 여부이다 (4-D2).
    bool instancingEnabled{false};

    /// @brief set 1과 push constant를 bindless 배열 경로로 쓸지 여부이다 (5-A4).
    bool bindless{true};

    /// @brief per-object draw를 간접 버퍼 기반 drawIndirect 경로로 기록할지 여부이다 (5-B2).
    bool indirect{false};

    /// @brief GPU 간접 인수 작성용 compute 셰이더 SPIR-V 워드 배열이다 (5-B3). 비면 CPU 경로를 유지한다.
    std::span<const std::uint32_t> indirectComputeShader;

    /// @brief 씬 패스 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 씬 패스 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> fragmentShader;

    /// @brief 인스턴스 드로우용 버텍스 단계 SPIR-V 워드 배열이다 (4-D3).
    std::span<const std::uint32_t> instancedVertexShader;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 버텍스 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureVertexShader;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 프래그먼트 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureFragmentShader;

    /// @brief bindless=false일 때 쓰는 per-texture 인스턴스 셰이더이다 (5-A4).
    std::span<const std::uint32_t> perTextureInstancedVertexShader;

    /// @brief 스카이 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyVertexShader;

    /// @brief 스카이 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyFragmentShader;

    /// @brief 그리드 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridVertexShader;

    /// @brief 그리드 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridFragmentShader;

    /// @brief 그림자 깊이 패스를 켤지 여부이다 (4-C1).
    bool shadowEnabled{false};

    /// @brief 그림자 맵 한 변의 픽셀 수이다 (4-C1).
    std::uint32_t shadowSize{2048u};

    /// @brief 그림자 3×3 PCF를 켤지 여부이다 (4-C2).
    bool shadowPcfEnabled{true};

    /// @brief 그림자 버텍스 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowVertexShader;

    /// @brief 그림자 프래그먼트 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowFragmentShader;
};

} // namespace nxt::renderer
