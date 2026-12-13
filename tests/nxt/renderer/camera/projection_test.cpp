#include <cmath>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/camera/projection.hpp>

namespace {

namespace math = ::nxt::math;
namespace renderer = ::nxt::renderer;

constexpr float kEpsilon = 1e-5f;

void checkVec3(const math::Vec3& actual, const math::Vec3& expected) {
    CHECK(actual.x == doctest::Approx(expected.x).epsilon(kEpsilon));
    CHECK(actual.y == doctest::Approx(expected.y).epsilon(kEpsilon));
    CHECK(actual.z == doctest::Approx(expected.z).epsilon(kEpsilon));
}

} // namespace

TEST_CASE("기본 투영 파라미터는 유효하고 행렬 생성이 결정적이다") {
    const renderer::ProjectionValidation validation =
        renderer::validateProjectionParameters(renderer::kDefaultProjectionParameters);
    CHECK(validation.ok());
    CHECK(validation.error == renderer::ProjectionError::None);

    const renderer::ProjectionCreateResult first = renderer::createProjection(renderer::kDefaultProjectionParameters);
    const renderer::ProjectionCreateResult second = renderer::createProjection(renderer::kDefaultProjectionParameters);
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    CHECK(first.projection.validate().ok());

    CHECK(first.projection.fovYRadians == renderer::kDefaultProjectionParameters.fovYRadians);
    CHECK(first.projection.aspect == renderer::kDefaultProjectionParameters.aspect);
    CHECK(first.projection.nearPlane == renderer::kDefaultProjectionParameters.nearPlane);
    CHECK(first.projection.farPlane == renderer::kDefaultProjectionParameters.farPlane);

    const math::Mat4 firstMatrix = first.projection.matrix();
    const math::Mat4 repeatedMatrix = first.projection.matrix();
    const math::Mat4 secondMatrix = second.projection.matrix();
    for (std::uint32_t row = 0; row < 4u; ++row) {
        for (std::uint32_t column = 0; column < 4u; ++column) {
            // 결정성은 근사가 아니라 비트 단위 동일함으로 확인한다.
            CHECK(firstMatrix(row, column) == repeatedMatrix(row, column));
            CHECK(firstMatrix(row, column) == secondMatrix(row, column));
        }
    }
}

TEST_CASE("원근 투영 행렬은 Vulkan 클립 공간으로 매핑한다") {
    renderer::Projection projection{};
    projection.fovYRadians = renderer::kPiRadians * 0.5f;
    projection.aspect = 1.0f;
    projection.nearPlane = 1.0f;
    projection.farPlane = 10.0f;

    const math::Mat4 matrix = projection.matrix();

    // Vulkan NDC 깊이 범위는 [0, 1]이다.
    checkVec3(math::transformPoint(matrix, math::Vec3{0.0f, 0.0f, -1.0f}), math::Vec3{0.0f, 0.0f, 0.0f});
    checkVec3(math::transformPoint(matrix, math::Vec3{0.0f, 0.0f, -10.0f}), math::Vec3{0.0f, 0.0f, 1.0f});

    // 원근 나눗셈: w = -z
    CHECK(matrix(3, 2) == -1.0f);
    CHECK(matrix(3, 3) == 0.0f);

    // FOV 90도, aspect 2에서 (1, 0, -1)은 x = 0.5로 간다.
    renderer::Projection wide = projection;
    wide.aspect = 2.0f;
    CHECK(math::transformPoint(wide.matrix(), math::Vec3{1.0f, 0.0f, -1.0f}).x ==
          doctest::Approx(0.5f).epsilon(kEpsilon));

    // Vulkan NDC는 y가 아래로 증가하므로 위쪽 점의 y는 음수가 된다.
    CHECK(math::transformPoint(matrix, math::Vec3{0.0f, 1.0f, -1.0f}).y == doctest::Approx(-1.0f).epsilon(kEpsilon));
}

TEST_CASE("투영 생성은 잘못된 파라미터를 명시적 오류로 거부한다") {
    const auto expectError = [](const renderer::ProjectionParameters& parameters, renderer::ProjectionError expected) {
        const renderer::ProjectionValidation validation = renderer::validateProjectionParameters(parameters);
        CHECK(!validation.ok());
        CHECK(validation.error == expected);

        const renderer::ProjectionCreateResult created = renderer::createProjection(parameters);
        CHECK(!created.ok());
        CHECK(created.error == expected);
    };

    renderer::ProjectionParameters nearEqualsFar{};
    nearEqualsFar.nearPlane = 10.0f;
    nearEqualsFar.farPlane = 10.0f;
    expectError(nearEqualsFar, renderer::ProjectionError::InvalidFarPlane);

    renderer::ProjectionParameters nearBeyondFar{};
    nearBeyondFar.nearPlane = 20.0f;
    nearBeyondFar.farPlane = 10.0f;
    expectError(nearBeyondFar, renderer::ProjectionError::InvalidFarPlane);

    renderer::ProjectionParameters zeroNear{};
    zeroNear.nearPlane = 0.0f;
    expectError(zeroNear, renderer::ProjectionError::InvalidNearPlane);

    renderer::ProjectionParameters negativeNear{};
    negativeNear.nearPlane = -0.5f;
    expectError(negativeNear, renderer::ProjectionError::InvalidNearPlane);

    renderer::ProjectionParameters zeroFieldOfView{};
    zeroFieldOfView.fovYRadians = 0.0f;
    expectError(zeroFieldOfView, renderer::ProjectionError::InvalidFieldOfView);

    renderer::ProjectionParameters straightFieldOfView{};
    straightFieldOfView.fovYRadians = renderer::kPiRadians;
    expectError(straightFieldOfView, renderer::ProjectionError::InvalidFieldOfView);

    renderer::ProjectionParameters negativeFieldOfView{};
    negativeFieldOfView.fovYRadians = -1.0f;
    expectError(negativeFieldOfView, renderer::ProjectionError::InvalidFieldOfView);

    renderer::ProjectionParameters zeroAspect{};
    zeroAspect.aspect = 0.0f;
    expectError(zeroAspect, renderer::ProjectionError::InvalidAspect);

    renderer::ProjectionParameters negativeAspect{};
    negativeAspect.aspect = -1.0f;
    expectError(negativeAspect, renderer::ProjectionError::InvalidAspect);

    renderer::ProjectionParameters nonFiniteFieldOfView{};
    nonFiniteFieldOfView.fovYRadians = std::numeric_limits<float>::quiet_NaN();
    expectError(nonFiniteFieldOfView, renderer::ProjectionError::NonFiniteParameter);

    renderer::ProjectionParameters infiniteAspect{};
    infiniteAspect.aspect = std::numeric_limits<float>::infinity();
    expectError(infiniteAspect, renderer::ProjectionError::NonFiniteParameter);

    renderer::ProjectionParameters nonFiniteNear{};
    nonFiniteNear.nearPlane = std::numeric_limits<float>::quiet_NaN();
    expectError(nonFiniteNear, renderer::ProjectionError::NonFiniteParameter);

    renderer::ProjectionParameters infiniteFar{};
    infiniteFar.farPlane = std::numeric_limits<float>::infinity();
    expectError(infiniteFar, renderer::ProjectionError::NonFiniteParameter);
}

TEST_CASE("투영 검증은 고정된 순서로 첫 오류만 보고한다") {
    renderer::ProjectionParameters fieldOfViewBeforeAspect{};
    fieldOfViewBeforeAspect.fovYRadians = -1.0f;
    fieldOfViewBeforeAspect.aspect = -1.0f;
    CHECK(renderer::validateProjectionParameters(fieldOfViewBeforeAspect).error ==
          renderer::ProjectionError::InvalidFieldOfView);

    renderer::ProjectionParameters aspectBeforeNear{};
    aspectBeforeNear.aspect = 0.0f;
    aspectBeforeNear.nearPlane = 0.0f;
    CHECK(renderer::validateProjectionParameters(aspectBeforeNear).error == renderer::ProjectionError::InvalidAspect);

    renderer::ProjectionParameters nearBeforeFar{};
    nearBeforeFar.nearPlane = 0.0f;
    nearBeforeFar.farPlane = -1.0f;
    CHECK(renderer::validateProjectionParameters(nearBeforeFar).error == renderer::ProjectionError::InvalidNearPlane);

    renderer::ProjectionParameters nonFiniteBeforeAll{};
    nonFiniteBeforeAll.fovYRadians = -1.0f;
    nonFiniteBeforeAll.farPlane = std::numeric_limits<float>::infinity();
    CHECK(renderer::validateProjectionParameters(nonFiniteBeforeAll).error ==
          renderer::ProjectionError::NonFiniteParameter);
}

TEST_CASE("Projection::validate는 현재 필드를 검사하고 matrix는 즉시 반영한다") {
    renderer::Projection projection{};
    CHECK(projection.validate().ok());

    projection.nearPlane = 0.0f;
    CHECK(projection.validate().error == renderer::ProjectionError::InvalidNearPlane);

    projection.nearPlane = 0.1f;
    projection.farPlane = 0.1f;
    CHECK(projection.validate().error == renderer::ProjectionError::InvalidFarPlane);

    projection.farPlane = 100.0f;
    projection.aspect = 1.0f;
    const float baseFocal = projection.matrix()(0, 0);

    // perspective(0, 0)은 focal / aspect이므로 종횡비가 행렬에 즉시 반영된다.
    projection.aspect = 2.0f;
    CHECK(projection.matrix()(0, 0) == doctest::Approx(baseFocal * 0.5f).epsilon(kEpsilon));
}
