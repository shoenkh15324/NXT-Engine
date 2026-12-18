#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>

namespace nxt::renderer {

/**
 * @brief 오브젝트 하나를 그릴 때 정점 셰이더로 넘기는 push constant이다 (4-B2 개정).
 *
 * scene.vert의 `layout(push_constant) uniform ObjectPushConstants`와 같은
 * std430 배치여야 한다. mat4는 16바이트 정렬 64바이트이므로 uTransform이 offset 0,
 * color가 offset 64, params가 offset 80이고 전체 크기는 96바이트이다.
 *
 * 프레임 공통 카메라 행렬은 set 0의 uniform block으로 넘어가므로 여기에는
 * 오브젝트 변환만 담는다.
 *
 * @note 값 타입이다. ScenePass가 draw마다 하나씩 만들어 기록한다.
 */
struct alignas(16) ObjectPushConstants {
    /// @brief 오브젝트 변환이다. World 공간은 모델 행렬, Clip 공간(Phase 1 회귀)은
    ///        오브젝트 -> clip 변환이다. 공간 구분은 params.w를 따른다.
    math::Mat4 transform{};

    /// @brief base color factor이다. 텍스처가 있으면 곱해진다.
    math::Vec4 color{};

    /// @brief x는 텍스처 사용, y는 metallic, z는 roughness,
    ///        w는 공간 표시(0이면 World, 1이면 Clip)이다.
    math::Vec4 params{};
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(offsetof(ObjectPushConstants, transform) == 0, "uTransform은 offset 0에 있어야 한다.");
static_assert(offsetof(ObjectPushConstants, color) == 64, "color는 offset 64에 있어야 한다.");
static_assert(offsetof(ObjectPushConstants, params) == 80, "params는 offset 80에 있어야 한다.");
static_assert(sizeof(ObjectPushConstants) == 96, "오브젝트 push constant는 96바이트여야 한다.");
static_assert(alignof(ObjectPushConstants) == 16, "오브젝트 push constant는 16바이트 정렬이어야 한다.");

/// @brief push constant 블록의 바이트 크기이다. 파이프라인 layout과 같아야 한다.
inline constexpr std::uint32_t kObjectPushConstantSize = static_cast<std::uint32_t>(sizeof(ObjectPushConstants));

/// @brief params.w의 World 공간 표시 값이다. scene.vert의 분기와 같아야 한다.
inline constexpr float kObjectSpaceWorld = 0.0f;

/// @brief params.w의 Clip 공간 표시 값이다. 0.5보다 크면 셰이더가 프레임 행렬을 곱하지 않는다.
inline constexpr float kObjectSpaceClip = 1.0f;

} // namespace nxt::renderer
