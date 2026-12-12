#include <doctest/doctest.h>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/math/mat4.hpp>

namespace {

namespace math = ::nxt::math;

[[nodiscard]]
constexpr math::Aabb box(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) noexcept {
    return math::Aabb{
        .min = {minX, minY, minZ},
        .max = {maxX, maxY, maxZ},
    };
}

} // namespace

TEST_CASE("viewProjection 프러스텀은 카메라 앞 상자를 포함한다") {
    const math::Mat4 viewProjection =
        math::perspective(1.04719755f, 16.0f / 9.0f, 0.1f, 100.0f) *
        math::lookAt(math::Vec3{0.0f, 0.0f, 4.0f}, math::Vec3{0.0f, 0.0f, 0.0f}, math::Vec3{0.0f, 1.0f, 0.0f});

    const math::Frustum frustum = math::Frustum::fromViewProjection(viewProjection);

    CHECK(math::intersects(box(-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f), frustum));
}

TEST_CASE("viewProjection 프러스텀은 뒤·옆·가까운 평면 밖 상자를 제외한다") {
    const math::Mat4 viewProjection =
        math::perspective(1.04719755f, 16.0f / 9.0f, 0.1f, 100.0f) *
        math::lookAt(math::Vec3{0.0f, 0.0f, 4.0f}, math::Vec3{0.0f, 0.0f, 0.0f}, math::Vec3{0.0f, 1.0f, 0.0f});

    const math::Frustum frustum = math::Frustum::fromViewProjection(viewProjection);

    CHECK_FALSE(math::intersects(box(-0.5f, -0.5f, 4.5f, 0.5f, 0.5f, 5.5f), frustum));   // 카메라 뒤
    CHECK_FALSE(math::intersects(box(20.0f, 0.0f, -0.5f, 21.0f, 1.0f, 0.5f), frustum));  // 오른쪽 밖
    CHECK_FALSE(math::intersects(box(-0.5f, -0.5f, 3.95f, 0.5f, 0.5f, 3.99f), frustum)); // near보다 가까움
}

TEST_CASE("viewProjection 프러스텀은 far 평면 밖 상자를 제외한다") {
    const math::Mat4 viewProjection =
        math::perspective(1.04719755f, 16.0f / 9.0f, 0.1f, 100.0f) *
        math::lookAt(math::Vec3{0.0f, 0.0f, 4.0f}, math::Vec3{0.0f, 0.0f, 0.0f}, math::Vec3{0.0f, 1.0f, 0.0f});

    const math::Frustum frustum = math::Frustum::fromViewProjection(viewProjection);

    // eye가 z=4이고 far가 100이므로 z=-96보다 먼 상자는 밖이다.
    CHECK_FALSE(math::intersects(box(-0.5f, -0.5f, -120.0f, 0.5f, 0.5f, -110.0f), frustum));
}
