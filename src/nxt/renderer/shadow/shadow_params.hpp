#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>

namespace nxt::renderer {

/// @brief 그림자 패스 파이프라인의 slope-scaled depth bias 상수 배율이다.
inline constexpr float kShadowDepthBiasConstantFactor = 1.23f;

/// @brief 그림자 패스 파이프라인의 slope-scaled depth bias 기울기 배율이다.
inline constexpr float kShadowDepthBiasSlopeFactor = 1.75f;

/// @brief depth bias 상한이다. 0이면 상한을 쓰지 않는다.
inline constexpr float kShadowDepthBiasClamp = 0.0f;

/// @brief normal offset 스케일이다. 표면 노멀 방향으로 월드 단위만큼 띄운다.
inline constexpr float kShadowNormalOffsetScale = 0.001f;

/// @brief ShadowParams descriptor set 번호이다 (set 2).
inline constexpr std::uint32_t kShadowParamsSet = 2;

/// @brief ShadowParams uniform buffer binding 번호이다.
inline constexpr std::uint32_t kShadowParamsBinding = 0;

/// @brief 그림자 맵 비교 샘플러 binding 번호이다.
inline constexpr std::uint32_t kShadowMapBinding = 1;

/// @brief ShadowParams uniform block의 바이트 크기이다.
inline constexpr std::uint32_t kShadowParamsSize = 112;

/**
 * @brief 그림자 샘플링 파라미터이다 (set 2, binding 0 uniform buffer).
 *
 * scene.frag의 `layout(set = 2, binding = 0) uniform ShadowParams`와 같은
 * std140 배치여야 한다. mat4 하나가 offset 0(64바이트)을 차지하고 vec4 세 개가
 * 64/80/96에 온다.
 *
 * x/y/z bias 값은 그림자 패스 래스터라이저의 depth bias와 같은 값이며,
 * w normal offset은 프래그먼트가 월드 위치를 표면 노멀 방향으로 띄우는 데 쓴다.
 */
struct alignas(16) ShadowParams {
    /// @brief 월드 -> 광원 clip 행렬이다.
    math::Mat4 lightViewProjection{};

    /// @brief xy는 그림자 맵 UV 기준 텍셀 크기(1/해상도)이고 zw는 예약이다.
    math::Vec4 shadowTexelSize{};

    /// @brief x=constant, y=slope, z=clamp, w=normal offset 스케일이다.
    math::Vec4 biasParams{};

    /// @brief x=PCF 활성(0/1), y=샘플 수(9), z=그림자 활성(0/1), w는 예약이다.
    math::Vec4 pcfParams{};
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(offsetof(ShadowParams, lightViewProjection) == 0, "lightViewProjection은 offset 0이어야 한다.");
static_assert(offsetof(ShadowParams, shadowTexelSize) == 64, "shadowTexelSize는 offset 64여야 한다.");
static_assert(offsetof(ShadowParams, biasParams) == 80, "biasParams는 offset 80이어야 한다.");
static_assert(offsetof(ShadowParams, pcfParams) == 96, "pcfParams는 offset 96이어야 한다.");
static_assert(sizeof(ShadowParams) == kShadowParamsSize, "ShadowParams는 112바이트여야 한다.");
static_assert(alignof(ShadowParams) == 16, "ShadowParams는 16바이트 정렬이어야 한다.");

} // namespace nxt::renderer
