#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief 프레임 공통 uniform이 놓이는 descriptor set 번호이다.
 *
 * triangle.vert의 `layout(set = 1, ...)`과 같아야 한다. set 0은 base color
 * 텍스처가 쓴다 (texture_sampler.hpp).
 */
inline constexpr std::uint32_t kFrameUniformSet = 1;

/// @brief 프레임 공통 uniform의 binding 번호이다. triangle.vert와 같아야 한다.
inline constexpr std::uint32_t kFrameUniformBinding = 0;

/**
 * @brief Renderer가 미리 만들어 두는 프레임 uniform 슬롯 수이다.
 *
 * Vulkan은 minImageCount 이상의 이미지를 돌려줄 수 있어 실제 레인 수가 3보다
 * 클 수 있다. 8은 일반적인 swapchain 이미지 수를 넉넉히 덮는다. 이보다 큰 레인
 * 인덱스가 오면 Renderer가 단언으로 멈춘다.
 */
inline constexpr std::uint32_t kMaxFrameUniformLanes = 8;

static_assert(kMaxFrameUniformLanes > 0, "프레임 uniform 슬롯이 하나 이상 있어야 한다.");

/**
 * @brief 정점 셰이더에 넘기는 프레임 공통 행렬이다.
 *
 * GLSL의 `uniform FrameUniforms { mat4 uView; mat4 uProjection; }`과 같은
 * std140 배치여야 한다. mat4는 16바이트 정렬 64바이트이므로 두 행렬이
 * offset 0과 64에 놓이고 전체 크기는 128바이트이다.
 *
 * @note 값 타입이다. Renderer가 프레임 레인마다 하나씩 만들어 두고 매 프레임
 *       HostCoherent 메모리에 복사한다.
 */
struct alignas(16) FrameUniformData {
    /// @brief 월드 -> 뷰 변환이다.
    math::Mat4 view{};

    /// @brief 뷰 -> clip 변환이다.
    math::Mat4 projection{};
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(offsetof(FrameUniformData, view) == 0, "uView는 offset 0에 있어야 한다.");
static_assert(offsetof(FrameUniformData, projection) == 64, "uProjection은 offset 64에 있어야 한다.");
static_assert(sizeof(FrameUniformData) == 128, "프레임 uniform 블록은 128바이트여야 한다.");

/// @brief 프레임 공통 uniform buffer 하나를 받는 descriptor binding이다.
[[nodiscard]]
constexpr rhi::DescriptorBinding frameUniformBinding() noexcept {
    return rhi::DescriptorBinding{
        .binding = kFrameUniformBinding,
        .type = rhi::DescriptorType::UniformBuffer,
        .stage = rhi::ShaderStage::Vertex,
    };
}

} // namespace nxt::renderer
