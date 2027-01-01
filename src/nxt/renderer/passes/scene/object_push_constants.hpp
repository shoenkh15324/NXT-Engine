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
    math::Mat4 transform{};

    /// @brief x=textureIndex, y=materialIndex, z=space(0 World, 1 Clip), w=unused이다.
    std::array<std::uint32_t, 4> indices{};
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(offsetof(ObjectPushConstants, transform) == 0, "uTransform은 offset 0에 있어야 한다.");
static_assert(offsetof(ObjectPushConstants, indices) == 64, "indices는 offset 64에 있어야 한다.");
static_assert(sizeof(ObjectPushConstants) == 80, "오브젝트 push constant는 80바이트여야 한다.");
static_assert(alignof(ObjectPushConstants) == 16, "오브젝트 push constant는 16바이트 정렬이어야 한다.");

/// @brief push constant 블록의 바이트 크기이다. 파이프라인 layout과 같아야 한다.
inline constexpr std::uint32_t kObjectPushConstantSize = static_cast<std::uint32_t>(sizeof(ObjectPushConstants));

/**
 * @brief bindless를 끄고 per-texture descriptor set을 쓸 때의 오브젝트 push constant이다 (5-A4).
 *
 * scene_pertexture.vert와 scene_pertexture.frag의 `ObjectPushConstants`와 같은
 * 배치여야 한다. mat4 64바이트 뒤에 color vec4 16바이트, params vec4 16바이트가
 * 이어져 전체 96바이트이다.
 *
 * params는 x=useTexture, y=metallic, z=roughness, w=공간(0=World, 1=Clip)이다.
 */
struct alignas(16) PerTextureObjectPushConstants {
    math::Mat4 transform{};

    /// @brief base color factor이다.
    math::Vec4 color{1.0f, 1.0f, 1.0f, 1.0f};

    /// @brief x=useTexture, y=metallic, z=roughness, w=space(0 World, 1 Clip)이다.
    math::Vec4 params{0.0f, 0.0f, 1.0f, 0.0f};
};

static_assert(offsetof(PerTextureObjectPushConstants, transform) == 0,
              "uTransform은 offset 0에 있어야 한다.");
static_assert(offsetof(PerTextureObjectPushConstants, color) == 64, "color는 offset 64에 있어야 한다.");
static_assert(offsetof(PerTextureObjectPushConstants, params) == 80, "params는 offset 80에 있어야 한다.");
static_assert(sizeof(PerTextureObjectPushConstants) == 96, "per-texture push constant는 96바이트여야 한다.");
static_assert(alignof(PerTextureObjectPushConstants) == 16, "per-texture push constant는 16바이트 정렬이어야 한다.");

/// @brief per-texture push constant 블록의 바이트 크기이다. 파이프라인 layout과 같아야 한다.
inline constexpr std::uint32_t kPerTextureObjectPushConstantSize =
    static_cast<std::uint32_t>(sizeof(PerTextureObjectPushConstants));

/**
 * @brief 다중 간접 드로우 scene 셰이더가 읽는 세그먼트 기준 레코드 인덱스이다 (5-C5).
 *
 * 오브젝트별 변환·재질 데이터는 프레임 슬롯 storage buffer의 ObjectRecord로 옮기고,
 * push constant에는 이번 세그먼트의 레코드 시작 인덱스만 담는다.
 */
struct alignas(4) IndirectDrawConstants {
    /// @brief 이 세그먼트의 첫 ObjectRecord 인덱스이다.
    std::uint32_t recordBase{0};
};

static_assert(sizeof(IndirectDrawConstants) == 4, "간접 draw push constant는 4바이트여야 한다.");
static_assert(alignof(IndirectDrawConstants) == 4, "간접 draw push constant는 4바이트 정렬이어야 한다.");

/// @brief 다중 간접 draw push constant 블록의 바이트 크기이다.
inline constexpr std::uint32_t kIndirectDrawPushConstantSize =
    static_cast<std::uint32_t>(sizeof(IndirectDrawConstants));

/// @brief params.w의 World 공간 표시 값이다. scene.vert의 분기와 같아야 한다.
inline constexpr std::uint32_t kObjectSpaceWorld = 0u;

/// @brief params.w의 Clip 공간 표시 값이다. 0.5보다 크면 셰이더가 프레임 행렬을 곱하지 않는다.
inline constexpr std::uint32_t kObjectSpaceClip = 1u;

} // namespace nxt::renderer
