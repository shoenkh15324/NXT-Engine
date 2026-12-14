#include <doctest/doctest.h>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/math/mat4.hpp>

namespace {

constexpr nxt::math::Frustum kFrustum = nxt::math::Frustum::clipSpace();

[[nodiscard]]
constexpr nxt::math::Aabb box(float minX, float minY, float minZ, float maxX, float maxY, float maxZ) noexcept {
    return nxt::math::Aabb{
        .min = {minX, minY, minZ},
        .max = {maxX, maxY, maxZ},
    };
}

} // namespace

TEST_CASE("프러스텀 내부의 AABB는 겹친다") {
    constexpr auto bounds = box(-0.5f, -0.5f, 0.25f, 0.5f, 0.5f, 0.75f);

    CHECK(nxt::math::intersects(bounds, kFrustum));
}

TEST_CASE("프러스텀 외부의 AABB는 겹치지 않는다.") {
    // 여섯 평면 각각의 바깥으로 완전히 벗어난 상자이다.
    constexpr nxt::math::Aabb outside[]{
        box(1.5f, -0.5f, 0.25f, 2.0f, 0.5f, 0.75f),   // 오른쪽
        box(-2.0f, -0.5f, 0.25f, -1.5f, 0.5f, 0.75f), // 왼쪽
        box(-0.5f, 1.5f, 0.25f, 0.5f, 2.0f, 0.75f),   // 위
        box(-0.5f, -2.0f, 0.25f, 0.5f, -1.5f, 0.75f), // 아래
        box(-0.5f, -0.5f, -1.0f, 0.5f, 0.5f, -0.5f),  // 가까운 평면보다 뒤
        box(-0.5f, -0.5f, 1.5f, 0.5f, 0.5f, 2.0f),    // 먼 평면보다 앞}
    };

    for (const nxt::math::Aabb& bounds : outside) {
        CHECK_FALSE(nxt::math::intersects(bounds, kFrustum));
    }
}

TEST_CASE("프러스텀 경계를 걸친 AABB는 겹친다.") {
    constexpr auto straddling = box(0.5f, -0.5f, 0.25f, 1.5f, 0.5f, 0.75f); // x = 1을 가로지른다.
    CHECK(nxt::math::intersects(straddling, kFrustum));

    constexpr auto touching = box(-1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f); // 여섯 평면에 정확히 닿는다.
    CHECK(nxt::math::intersects(touching, kFrustum));
}

TEST_CASE("회전 변환은 상자의 모든 꼭짓점을 감싸는 보수적 AABB를 만든다.") {
    const nxt::math::Aabb unitQuad = box(-0.5f, -0.5f, 0.0f, 0.5f, 0.5f, 0.0f);
    const nxt::math::Mat4 model = nxt::math::translation(nxt::math::Vec3{2.0f, -1.0f, -3.0f}) *
                                  nxt::math::rotationZ(0.78539816f) * nxt::math::scale(2.0f);

    const nxt::math::Aabb world = nxt::math::transformed(unitQuad, model);

    // 반폭 1인 정사각형을 45도 돌리면 x·y 반폭이 √2가 된다.
    constexpr float kRotatedHalfExtent = 1.41421356f;
    CHECK(world.min.x == doctest::Approx(2.0f - kRotatedHalfExtent).epsilon(1e-5f));
    CHECK(world.max.x == doctest::Approx(2.0f + kRotatedHalfExtent).epsilon(1e-5f));
    CHECK(world.min.y == doctest::Approx(-1.0f - kRotatedHalfExtent).epsilon(1e-5f));
    CHECK(world.max.y == doctest::Approx(-1.0f + kRotatedHalfExtent).epsilon(1e-5f));

    // z=0인 평면이므로 이동한 z에 그대로 남는다.
    CHECK(world.min.z == doctest::Approx(-3.0f).epsilon(1e-5f));
    CHECK(world.max.z == doctest::Approx(-3.0f).epsilon(1e-5f));
}

TEST_CASE("광선은 AABB 정면을 맞히고 진입 거리를 반환한다") {
    const nxt::math::Aabb bounds = box(-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f);

    const auto hit = nxt::math::rayIntersect(bounds, {0.0f, 0.0f, -2.0f}, {0.0f, 0.0f, 1.0f});
    REQUIRE(hit.has_value());
    CHECK(*hit == doctest::Approx(1.5f).epsilon(1e-5f));

    // 거리 1 이내의 상자도 실제 진입 거리를 반환한다 (nearest 초기화 회귀 방지).
    const auto closeHit = nxt::math::rayIntersect(bounds, {0.0f, 0.0f, -1.0f}, {0.0f, 0.0f, 1.0f});
    REQUIRE(closeHit.has_value());
    CHECK(*closeHit == doctest::Approx(0.5f).epsilon(1e-5f));
}

TEST_CASE("광선이 빗나가거나 상자가 뒤에 있으면 교차하지 않는다") {
    const nxt::math::Aabb bounds = box(-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f);

    CHECK_FALSE(nxt::math::rayIntersect(bounds, {2.0f, 0.0f, -2.0f}, {0.0f, 0.0f, 1.0f}).has_value());
    CHECK_FALSE(nxt::math::rayIntersect(bounds, {0.0f, 0.0f, -2.0f}, {0.0f, 0.0f, -1.0f}).has_value());
}

TEST_CASE("광선 원점이 AABB 안에 있으면 진입 거리는 0이다") {
    const nxt::math::Aabb bounds = box(-0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f);

    const auto hit = nxt::math::rayIntersect(bounds, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f});
    REQUIRE(hit.has_value());
    CHECK(*hit == doctest::Approx(0.0f).epsilon(1e-5f));
}
