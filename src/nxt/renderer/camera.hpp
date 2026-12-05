#pragma once

#include <nxt/math/frustum.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>

namespace nxt::renderer {

/**
 * @brief 2-A5의 고정 카메라이다.
 *
 * 오른손 좌표계에서 -Z를 바라본다. Phase 2-A는 카메라를 조작하지 않으므로
 * 위치·시야각·평면 거리를 값으로 고정한다.
 *
 * @note 값 타입이다. Engine이 하나를 소유하고 매 프레임 aspect만 바꿔 쓴다.
 */
struct Camera {
    /// @brief 카메라 위치이다.
    math::Vec3 eye{0.0f, 0.0f, 4.0f};

    /// @brief 바라보는 점이다.
    math::Vec3 target{0.0f, 0.0f, 0.0f};

    /// @brief 위쪽 방향이다. 시선과 평행하지 않아야 한다.
    math::Vec3 up{0.0f, 1.0f, 0.0f};

    /// @brief 세로 시야각이다. 60도.
    float fovYRadians = 1.04719755f;

    /// @brief 가까운 평면 거리이다.
    float nearPlane = 0.1f;

    /// @brief 먼 평면 거리이다.
    float farPlane = 100.0f;

    /// @brief 월드 -> 뷰 변환이다.
    [[nodiscard]]
    math::Mat4 view() const noexcept {
        return math::lookAt(eye, target, up);
    }

    /// @brief 뷰 -> clip 변환이다.
    [[nodiscard]]
    math::Mat4 projection(float aspect) const noexcept {
        return math::perspective(fovYRadians, aspect, nearPlane, farPlane);
    }

    /// @brief 월드 -> clip 변환이다.
    [[nodiscard]]
    math::Mat4 viewProjection(float aspect) const noexcept {
        return projection(aspect) * view();
    }

    /// @brief 실제 변환에서 추출한 월드 공간 프러스텀이다.
    [[nodiscard]]
    math::Frustum frustum(float aspect) const noexcept {
        return math::Frustum::fromViewProjection(viewProjection(aspect));
    }
};

} // namespace nxt::renderer
