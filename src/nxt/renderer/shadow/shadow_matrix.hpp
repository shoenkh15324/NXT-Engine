#pragma once

#include <cstdint>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <optional>

namespace nxt::renderer {

class World;

/// @brief 기본 그림자 맵 한 변의 픽셀 수이다.
inline constexpr std::uint32_t kDefaultShadowSize = 2048u;

/**
 * @brief 방향광 그림자 패스에 넘기는 광원 행렬 묶음이다.
 */
struct ShadowMatrix {
    /// @brief 월드 -> 광원 공간 뷰 행렬이다.
    math::Mat4 view{};

    /// @brief 광원 공간 -> clip 정사영 행렬이다.
    math::Mat4 projection{};

    /// @brief 월드 -> 광원 clip 행렬이다.
    math::Mat4 viewProjection{};

    /// @brief 광원 시점의 near 평면 거리이다.
    float nearPlane{0.0f};

    /// @brief 광원 시점의 far 평면 거리이다.
    float farPlane{0.0f};

    /// @brief 광원 공간 X축의 월드 단위 텍셀 크기이다.
    float texelWidth{0.0f};

    /// @brief 광원 공간 Y축의 월드 단위 텍셀 크기이다.
    float texelHeight{0.0f};

    /// @brief 계산이 유효한지 여부이다.
    bool valid{false};
};

/**
 * @brief World 공간 오브젝트들의 AABB 합집합을 반환한다.
 *
 * Clip 공간 회귀 오브젝트는 그림자 캐스터가 아니므로 제외한다.
 *
 * @param[in] world 계산할 렌더 월드.
 * @return World 공간 오브젝트가 하나 이상 있으면 합집합 AABB, 없으면 nullopt.
 */
[[nodiscard]]
std::optional<math::Aabb> sceneWorldBounds(const World& world) noexcept;

/**
 * @brief 씬 AABB를 덮는 방향광 직교 그림자 행렬을 만든다 (4-C1).
 *
 * 빛의 방향은 월드 공간 표면 -> 광원 방향 단위 벡터이다. 광원 공간의 X/Y 경계는
 * 텍셀 크기에 맞춰 스냅하고, Z는 씬 AABB 전체를 덮도록 near/far를 계산한다.
 *
 * @param[in] sceneBounds          World 공간 씬 AABB.
 * @param[in] lightDirectionWorld  표면 -> 광원 방향.
 * @param[in] shadowSize           그림자 맵 한 변의 픽셀 수. 0이면 실패한다.
 * @return 계산한 행렬. 입력이 퇴화하면 valid=false이다.
 */
[[nodiscard]]
ShadowMatrix buildDirectionalShadowMatrix(const math::Aabb& sceneBounds, const math::Vec3& lightDirectionWorld,
                                          std::uint32_t shadowSize) noexcept;

} // namespace nxt::renderer
