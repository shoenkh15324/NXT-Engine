#pragma once

#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>

namespace nxt::math {

/**
 * @brief 이동·회전·크기로 모델 변환을 표현한다.
 *
 * 모델 행렬은 `T * Rz * Ry * Rx * S` 순서로 만든다. column-vector 규약이므로
 * 점에는 크기 → X 회전 → Y 회전 → Z 회전 → 이동 순으로 적용된다. 회전은
 * 라디안 오일러 각이며, 노드 계층 변환은 아직 다루지 않는다.
 *
 * @note 값 타입이다. 오브젝트 하나가 자기 변환을 값으로 들고 있는다.
 */
struct Transform {
    /// @brief 이동량이다. 월드 단위.
    Vec3 translation{};

    /// @brief X·Y·Z축 오일러 회전이다. 라디안.
    Vec3 rotationRadians{};

    /// @brief 축별 크기 배율이다. 기본값은 1이라 변환하지 않는다.
    Vec3 scale{1.0f, 1.0f, 1.0f};

    /**
     * @brief 이 변환을 나타내는 모델 행렬을 만든다.
     * @return `T * Rz * Ry * Rx * S`인 모델 행렬.
     */
    [[nodiscard]]
    inline Mat4 matrix() const noexcept {
        const Mat4 translate = nxt::math::translation(translation);
        const Mat4 rotate = nxt::math::rotationZ(rotationRadians.z) * nxt::math::rotationY(rotationRadians.y) *
                            nxt::math::rotationX(rotationRadians.x);
        return translate * rotate * nxt::math::scale(scale);
    }
};

} // namespace nxt::math
