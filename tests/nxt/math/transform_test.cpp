#include <cmath>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/math/mat4.hpp>
#include <nxt/math/transform.hpp>

using nxt::math::Mat4;
using nxt::math::rotationX;
using nxt::math::rotationY;
using nxt::math::rotationZ;
using nxt::math::scale;
using nxt::math::Transform;
using nxt::math::transformPoint;
using nxt::math::translation;
using nxt::math::Vec3;

namespace {

constexpr float kEpsilon = 1e-5f;
constexpr float kPi = 3.14159265358979323846f;

void checkMat4(const Mat4& actual, const Mat4& expected) {
    for (std::uint32_t row = 0; row < 4u; ++row) {
        for (std::uint32_t column = 0; column < 4u; ++column) {
            CHECK(actual(row, column) == doctest::Approx(expected(row, column)).epsilon(kEpsilon));
        }
    }
}

void checkVec3(const Vec3& actual, const Vec3& expected) {
    CHECK(actual.x == doctest::Approx(expected.x).epsilon(kEpsilon));
    CHECK(actual.y == doctest::Approx(expected.y).epsilon(kEpsilon));
    CHECK(actual.z == doctest::Approx(expected.z).epsilon(kEpsilon));
}

} // namespace

TEST_SUITE("math::Transform") {

    TEST_CASE("기본 Transform은 단위 행렬을 만든다") {
        checkMat4(Transform{}.matrix(), Mat4{});
    }

    TEST_CASE("이동만 있는 Transform은 이동 행렬과 같다") {
        const Vec3 offset{1.0f, -2.0f, 3.0f};
        checkMat4(Transform{.translation = offset}.matrix(), translation(offset));
    }

    TEST_CASE("크기만 있는 Transform은 축별 크기 행렬과 같다") {
        const Vec3 factors{2.0f, 3.0f, 4.0f};
        checkMat4(Transform{.scale = factors}.matrix(), scale(factors));
    }

    TEST_CASE("축별 회전은 기존 회전 행렬과 같다") {
        const float radians = 0.7f;

        checkMat4(Transform{.rotationRadians = {radians, 0.0f, 0.0f}}.matrix(), rotationX(radians));
        checkMat4(Transform{.rotationRadians = {0.0f, radians, 0.0f}}.matrix(), rotationY(radians));
        checkMat4(Transform{.rotationRadians = {0.0f, 0.0f, radians}}.matrix(), rotationZ(radians));
    }

    TEST_CASE("모델 행렬은 T * Rz * Ry * Rx * S 순서다") {
        const Transform transform{
            .translation = {1.0f, 2.0f, 3.0f},
            .rotationRadians = {0.30f, -0.40f, 0.50f},
            .scale = {2.0f, 3.0f, 4.0f},
        };

        const Mat4 expected = translation(transform.translation) * rotationZ(transform.rotationRadians.z) *
                              rotationY(transform.rotationRadians.y) * rotationX(transform.rotationRadians.x) *
                              scale(transform.scale);
        checkMat4(transform.matrix(), expected);
    }

    TEST_CASE("점은 크기 → 회전 → 이동 순서로 변환된다") {
        const Transform transform{
            .translation = {5.0f, -1.0f, 2.0f},
            .rotationRadians = {0.0f, kPi * 0.5f, 0.0f},
            .scale = {2.0f, 2.0f, 2.0f},
        };

        // (1,0,0) -> 크기 (2,0,0) -> yaw +90도 (0,0,-2) -> 이동 (5,-1,0)
        checkVec3(transformPoint(transform.matrix(), Vec3{1.0f, 0.0f, 0.0f}), Vec3{5.0f, -1.0f, 0.0f});
    }
}
