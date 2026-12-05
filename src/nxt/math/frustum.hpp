#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>

namespace nxt::math {

/**
 * @brief 프러스텀을 이루는 평면 하나이다.
 *
 * 평면의 안쪽은 dot(normal, point) + distance >= 0인 반공간이다. normal은
 * 바깥쪽을 가리키며, 단위 벡터이면 distance가 원점에서 평면까지의 부호 있는
 * 거리와 같은 의미를 갖는다.
 *
 * @note 값 타입이다. Frustum이 배열로 소유한다.
 */
struct Plane {
    /// @brief 평면의 바깥쪽을 가리키는 법선이다.
    Vec3 normal{};

    /// @brief 원점에서 평면까지의 부호 있는 거리이다.
    float distance = 0.0f;
};

/**
 * @brief 6평면 프러스텀이다.
 *
 * Phase 1의 clip-space 프러스텀과, 2-A5의 카메라 view/projection 프러스텀을
 * 모두 표현한다. 평면 순서는 왼쪽, 오른쪽, 아래, 위, 가까운, 먼이다.
 */
struct Frustum {
    /// @brief 6개 평면이다. 안쪽은 모든 평면의 양의 반공간이다.
    std::array<Plane, 6> planes{};

    /**
     * @brief 클립 공간의 고정 프러스텀을 만든다.
     */
    [[nodiscard]]
    static constexpr Frustum clipSpace() noexcept {
        return Frustum{{
            Plane{Vec3{1.0f, 0.0f, 0.0f}, 1.0f},  // 왼쪽:    x + 1 >= 0
            Plane{Vec3{-1.0f, 0.0f, 0.0f}, 1.0f}, // 오른쪽: -x + 1 >= 0
            Plane{Vec3{0.0f, 1.0f, 0.0f}, 1.0f},  // 아래:    y + 1 >= 0
            Plane{Vec3{0.0f, -1.0f, 0.0f}, 1.0f}, // 위:     -y + 1 >= 0
            Plane{Vec3{0.0f, 0.0f, 1.0f}, 0.0f},  // 가까운:   z >= 0
            Plane{Vec3{0.0f, 0.0f, -1.0f}, 1.0f}, // 먼:     -z + 1 >= 0
        }};
    }

    /**
     * @brief view/projection 행렬에서 월드 공간 프러스텀을 추출한다.
     *
     * column-vector 규약(clip = M * world)에서 각 평면은 행의 합·차로 나온다.
     * Vulkan NDC의 깊이 범위가 [0, 1]이므로 가까운 평면은 row2, 먼 평면은
     * row3 - row2이다.
     *
     * @param[in] viewProjection 월드 → clip 변환.
     * @return 정규화된 6평면. 월드 공간 AABB와 같은 공간에서 판정할 수 있다.
     */
    [[nodiscard]]
    static Frustum fromViewProjection(const Mat4& viewProjection) noexcept {
        const auto row = [&viewProjection](std::uint32_t r, std::uint32_t c) { return viewProjection(r, c); };

        const auto makePlane = [](float x, float y, float z, float w) noexcept {
            Plane plane{Vec3{x, y, z}, w};
            const float length = std::sqrt((x * x) + (y * y) + (z * z));
            if (length > 0.0f) {
                const float inverse = 1.0f / length;
                plane.normal = Vec3{x * inverse, y * inverse, z * inverse};
                plane.distance = w * inverse;
            }
            return plane;
        };

        return Frustum{{
            makePlane(row(3, 0) + row(0, 0), row(3, 1) + row(0, 1), row(3, 2) + row(0, 2), row(3, 3) + row(0, 3)),
            makePlane(row(3, 0) - row(0, 0), row(3, 1) - row(0, 1), row(3, 2) - row(0, 2), row(3, 3) - row(0, 3)),
            makePlane(row(3, 0) + row(1, 0), row(3, 1) + row(1, 1), row(3, 2) + row(1, 2), row(3, 3) + row(1, 3)),
            makePlane(row(3, 0) - row(1, 0), row(3, 1) - row(1, 1), row(3, 2) - row(1, 2), row(3, 3) - row(1, 3)),
            makePlane(row(2, 0), row(2, 1), row(2, 2), row(2, 3)),
            makePlane(row(3, 0) - row(2, 0), row(3, 1) - row(2, 1), row(3, 2) - row(2, 2), row(3, 3) - row(2, 3)),
        }};
    }
};

} // namespace nxt::math
