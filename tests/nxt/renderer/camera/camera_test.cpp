#include <cmath>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/camera/camera.hpp>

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

TEST_CASE("기본 카메라 파라미터는 유효하고 뷰 행렬이 결정적이다.") {
    const renderer::CameraValidation validation =
        renderer::validateCameraParameters(renderer::kDefaultCameraParameters);
    CHECK(validation.ok());
    CHECK(validation.error == renderer::CameraError::None);

    const renderer::CameraCreateResult first = renderer::createCamera(renderer::kDefaultCameraParameters);
    const renderer::CameraCreateResult second = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(first.ok());
    REQUIRE(second.ok());

    const math::Mat4 firstView = first.camera.view();
    const math::Mat4 repeatedView = first.camera.view();
    const math::Mat4 secondView = second.camera.view();
    for (std::uint32_t row = 0; row < 4u; ++row) {
        for (std::uint32_t column = 0; column < 4u; ++column) {
            // 결정성은 근사가 아니라 비트 단위 동일함으로 확인한다.
            CHECK(firstView(row, column) == repeatedView(row, column));
            CHECK(firstView(row, column) == secondView(row, column));
        }
    }

    // 카메라 위치는 뷰 공간 원점으로, target은 -Z 방향으로, up은 +Y로 간다.
    checkVec3(math::transformPoint(firstView, renderer::kDefaultCameraParameters.eye), math::Vec3{0.0f, 0.0f, 0.0f});
    checkVec3(math::transformPoint(firstView, renderer::kDefaultCameraParameters.target),
              math::Vec3{0.0f, 0.0f, -4.0f});
    checkVec3(math::transformDirection(firstView, renderer::kDefaultCameraParameters.up), math::Vec3{0.0f, 1.0f, 0.0f});
}

TEST_CASE("임의 위치의 카메라도 target을 뷰 공간 -Z에 둔다.") {
    renderer::CameraParameters parameters{};
    parameters.eye = math::Vec3{1.0f, 2.0f, 3.0f};
    parameters.target = math::Vec3{1.0f, 2.0f, 0.0f};

    const renderer::CameraCreateResult created = renderer::createCamera(parameters);
    REQUIRE(created.ok());

    const math::Mat4 view = created.camera.view();
    checkVec3(math::transformPoint(view, parameters.eye), math::Vec3{0.0f, 0.0f, 0.0f});
    checkVec3(math::transformPoint(view, parameters.target), math::Vec3{0.0f, 0.0f, -3.0f});
    checkVec3(math::transformDirection(view, parameters.up), math::Vec3{0.0f, 1.0f, 0.0f});
}

TEST_CASE("카메라 생성은 잘못된 파라미터를 명시적 오류로 거부한다") {
    const auto expectError = [](const renderer::CameraParameters& parameters, renderer::CameraError expected) {
        const renderer::CameraValidation validation = renderer::validateCameraParameters(parameters);
        CHECK(!validation.ok());
        CHECK(validation.error == expected);

        const renderer::CameraCreateResult created = renderer::createCamera(parameters);
        CHECK(!created.ok());
        CHECK(created.error == expected);
    };

    renderer::CameraParameters nearEqualsFar{};
    nearEqualsFar.nearPlane = 10.0f;
    nearEqualsFar.farPlane = 10.0f;
    expectError(nearEqualsFar, renderer::CameraError::InvalidFarPlane);

    renderer::CameraParameters nearBeyondFar{};
    nearBeyondFar.nearPlane = 20.0f;
    nearBeyondFar.farPlane = 10.0f;
    expectError(nearBeyondFar, renderer::CameraError::InvalidFarPlane);

    renderer::CameraParameters zeroNear{};
    zeroNear.nearPlane = 0.0f;
    expectError(zeroNear, renderer::CameraError::InvalidNearPlane);

    renderer::CameraParameters negativeNear{};
    negativeNear.nearPlane = -0.5f;
    expectError(negativeNear, renderer::CameraError::InvalidNearPlane);

    renderer::CameraParameters zeroFieldOfView{};
    zeroFieldOfView.fovYRadians = 0.0f;
    expectError(zeroFieldOfView, renderer::CameraError::InvalidFieldOfView);

    renderer::CameraParameters straightFieldOfView{};
    straightFieldOfView.fovYRadians = renderer::kPiRadians;
    expectError(straightFieldOfView, renderer::CameraError::InvalidFieldOfView);

    renderer::CameraParameters negativeFieldOfView{};
    negativeFieldOfView.fovYRadians = -1.0f;
    expectError(negativeFieldOfView, renderer::CameraError::InvalidFieldOfView);

    renderer::CameraParameters zeroAspect{};
    zeroAspect.aspect = 0.0f;
    expectError(zeroAspect, renderer::CameraError::InvalidAspect);

    renderer::CameraParameters negativeAspect{};
    negativeAspect.aspect = -1.0f;
    expectError(negativeAspect, renderer::CameraError::InvalidAspect);

    renderer::CameraParameters coincidentEyeAndTarget{};
    coincidentEyeAndTarget.eye = math::Vec3{1.0f, 1.0f, 1.0f};
    coincidentEyeAndTarget.target = math::Vec3{1.0f, 1.0f, 1.0f};
    expectError(coincidentEyeAndTarget, renderer::CameraError::DegenerateViewDirection);

    renderer::CameraParameters zeroUp{};
    zeroUp.up = math::Vec3{0.0f, 0.0f, 0.0f};
    expectError(zeroUp, renderer::CameraError::DegenerateUpVector);

    renderer::CameraParameters parallelUp{};
    parallelUp.up = math::Vec3{0.0f, 0.0f, -1.0f};
    expectError(parallelUp, renderer::CameraError::DegenerateUpVector);

    renderer::CameraParameters nonFiniteEye{};
    nonFiniteEye.eye.x = std::numeric_limits<float>::quiet_NaN();
    expectError(nonFiniteEye, renderer::CameraError::NonFiniteParameter);

    renderer::CameraParameters nonFiniteFieldOfView{};
    nonFiniteFieldOfView.fovYRadians = std::numeric_limits<float>::quiet_NaN();
    expectError(nonFiniteFieldOfView, renderer::CameraError::NonFiniteParameter);

    renderer::CameraParameters infiniteFar{};
    infiniteFar.farPlane = std::numeric_limits<float>::infinity();
    expectError(infiniteFar, renderer::CameraError::NonFiniteParameter);
}

TEST_CASE("검증은 고정된 순서로 첫 오류만 보고한다") {
    renderer::CameraParameters fieldOfViewBeforeAspect{};
    fieldOfViewBeforeAspect.fovYRadians = -1.0f;
    fieldOfViewBeforeAspect.aspect = -1.0f;
    CHECK(renderer::validateCameraParameters(fieldOfViewBeforeAspect).error ==
          renderer::CameraError::InvalidFieldOfView);

    renderer::CameraParameters aspectBeforeNear{};
    aspectBeforeNear.aspect = 0.0f;
    aspectBeforeNear.nearPlane = 0.0f;
    CHECK(renderer::validateCameraParameters(aspectBeforeNear).error == renderer::CameraError::InvalidAspect);

    renderer::CameraParameters nearBeforeFar{};
    nearBeforeFar.nearPlane = 0.0f;
    nearBeforeFar.farPlane = -1.0f;
    CHECK(renderer::validateCameraParameters(nearBeforeFar).error == renderer::CameraError::InvalidNearPlane);

    renderer::CameraParameters farBeforeDegeneration{};
    farBeforeDegeneration.eye = math::Vec3{0.0f, 0.0f, 0.0f};
    farBeforeDegeneration.target = math::Vec3{0.0f, 0.0f, 0.0f};
    farBeforeDegeneration.nearPlane = 5.0f;
    farBeforeDegeneration.farPlane = 1.0f;
    CHECK(renderer::validateCameraParameters(farBeforeDegeneration).error == renderer::CameraError::InvalidFarPlane);

    renderer::CameraParameters nonFiniteBeforeAll{};
    nonFiniteBeforeAll.fovYRadians = -1.0f;
    nonFiniteBeforeAll.farPlane = std::numeric_limits<float>::infinity();
    CHECK(renderer::validateCameraParameters(nonFiniteBeforeAll).error == renderer::CameraError::NonFiniteParameter);
}

TEST_CASE("setAspect는 유효한 값만 반영하고 실패하면 이전 값을 유지한다") {
    renderer::CameraCreateResult created = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(created.ok());

    renderer::Camera& camera = created.camera;
    const float originalAspect = camera.aspect;
    const math::Mat4 originalProjection = camera.projection();

    CHECK(camera.setAspect(2.0f) == renderer::CameraError::None);
    CHECK(camera.aspect == 2.0f);
    // perspective(0, 0)은 focal / aspect이므로 종횡비가 행렬에 즉시 반영된다.
    CHECK(camera.projection()(0, 0) ==
          doctest::Approx(originalProjection(0, 0) * (originalAspect / 2.0f)).epsilon(kEpsilon));

    CHECK(camera.setAspect(0.0f) == renderer::CameraError::InvalidAspect);
    CHECK(camera.aspect == 2.0f);

    CHECK(camera.setAspect(-1.0f) == renderer::CameraError::InvalidAspect);
    CHECK(camera.aspect == 2.0f);

    CHECK(camera.setAspect(std::numeric_limits<float>::quiet_NaN()) == renderer::CameraError::NonFiniteParameter);
    CHECK(camera.aspect == 2.0f);
}

TEST_CASE("setAspectFromSize는 리사이즈된 extent로 투영 행렬을 즉시 갱신한다") {
    renderer::CameraCreateResult created = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(created.ok());

    renderer::Camera& camera = created.camera;
    REQUIRE(renderer::setAspectFromSize(camera, 1280, 720) == renderer::CameraError::None);
    CHECK(camera.aspect == doctest::Approx(1280.0f / 720.0f).epsilon(kEpsilon));

    const float wideAspect = camera.aspect;
    const float wideScale = camera.projection()(0, 0);

    // 16:9에서 4:3으로 줄이면 aspect가 작아지고 x 스케일은 그만큼 커진다.
    REQUIRE(renderer::setAspectFromSize(camera, 1024, 768) == renderer::CameraError::None);
    CHECK(camera.aspect == doctest::Approx(4.0f / 3.0f).epsilon(kEpsilon));
    CHECK(camera.projection()(0, 0) == doctest::Approx(wideScale * (wideAspect / camera.aspect)).epsilon(kEpsilon));
}

TEST_CASE("리사이즈 후 3D 정사각형은 화면에서도 정사각형으로 그려진다") {
    renderer::Camera camera;
    constexpr std::uint32_t kWidth = 1024;
    constexpr std::uint32_t kHeight = 768;
    REQUIRE(renderer::setAspectFromSize(camera, kWidth, kHeight) == renderer::CameraError::None);

    // 뷰 공간 z=-1 평면의 정사각형 두 모서리를 NDC로 옮긴 뒤 뷰포트를 적용한다.
    const math::Mat4 projection = camera.projection();
    const math::Vec3 bottomLeft = math::transformPoint(projection, math::Vec3{-0.5f, -0.5f, -1.0f});
    const math::Vec3 topRight = math::transformPoint(projection, math::Vec3{0.5f, 0.5f, -1.0f});

    const float pixelWidth = std::abs(topRight.x - bottomLeft.x) * 0.5f * static_cast<float>(kWidth);
    const float pixelHeight = std::abs(topRight.y - bottomLeft.y) * 0.5f * static_cast<float>(kHeight);
    CHECK(pixelWidth == doctest::Approx(pixelHeight).epsilon(kEpsilon));
}

TEST_CASE("setAspectFromSize는 그릴 영역이 없으면 이전 종횡비를 유지한다") {
    renderer::CameraCreateResult created = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(created.ok());

    renderer::Camera& camera = created.camera;
    REQUIRE(camera.setAspect(2.0f) == renderer::CameraError::None);

    CHECK(renderer::setAspectFromSize(camera, 0, 0) == renderer::CameraError::InvalidAspect);
    CHECK(camera.aspect == 2.0f);

    CHECK(renderer::setAspectFromSize(camera, 800, 0) == renderer::CameraError::InvalidAspect);
    CHECK(camera.aspect == 2.0f);

    CHECK(renderer::setAspectFromSize(camera, 0, 600) == renderer::CameraError::InvalidAspect);
    CHECK(camera.aspect == 2.0f);
}

TEST_CASE("validate는 현재 필드를 검사한다") {
    renderer::Camera camera;
    CHECK(camera.validate().ok());

    camera.nearPlane = 0.0f;
    CHECK(camera.validate().error == renderer::CameraError::InvalidNearPlane);

    camera.nearPlane = 0.1f;
    camera.up = math::Vec3{0.0f, 0.0f, -1.0f};
    CHECK(camera.validate().error == renderer::CameraError::DegenerateUpVector);
}

TEST_CASE("move는 eye와 target을 함께 옮기고 뷰 행렬이 즉시 바뀐다") {
    renderer::CameraCreateResult created = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(created.ok());

    renderer::Camera& camera = created.camera;
    const math::Mat4 before = camera.view();

    CHECK(camera.move(math::Vec3{1.0f, 2.0f, -3.0f}) == renderer::CameraError::None);
    CHECK(camera.eye.x == 1.0f);
    CHECK(camera.eye.y == 2.0f);
    CHECK(camera.eye.z == 1.0f);
    CHECK(camera.target.x == 1.0f);
    CHECK(camera.target.y == 2.0f);
    CHECK(camera.target.z == -3.0f);

    // 이동은 시선 거리와 up을 바꾸지 않는다.
    CHECK(math::length(camera.target - camera.eye) == doctest::Approx(4.0f).epsilon(kEpsilon));
    CHECK(camera.up.y == doctest::Approx(1.0f).epsilon(kEpsilon));

    // 캐시된 행렬이 없으므로 새 위치가 다음 view()에 바로 반영된다.
    const math::Mat4 after = camera.view();
    CHECK(after(0, 3) != before(0, 3));
    checkVec3(math::transformPoint(after, camera.target), math::Vec3{0.0f, 0.0f, -4.0f});
    CHECK(camera.validate().ok());
}

TEST_CASE("move는 비유한 이동량을 거부하고 카메라를 바꾸지 않는다") {
    renderer::Camera camera;
    const math::Vec3 originalEye = camera.eye;
    const math::Vec3 originalTarget = camera.target;

    const math::Vec3 nonFiniteOffset{std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};
    CHECK(camera.move(nonFiniteOffset) == renderer::CameraError::NonFiniteParameter);
    CHECK(camera.eye.x == originalEye.x);
    CHECK(camera.eye.y == originalEye.y);
    CHECK(camera.eye.z == originalEye.z);
    CHECK(camera.target.x == originalTarget.x);
    CHECK(camera.target.y == originalTarget.y);
    CHECK(camera.target.z == originalTarget.z);
}

TEST_CASE("rotate는 시선을 돌리고 거리를 유지한다") {
    // 오른손 Y축 기준 +90도 yaw: -Z를 보던 시선이 -X로 간다.
    const renderer::CameraCreateResult yawed = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(yawed.ok());
    renderer::Camera camera = yawed.camera;

    CHECK(camera.rotate(renderer::kPiRadians * 0.5f, 0.0f) == renderer::CameraError::None);
    checkVec3(camera.target, math::Vec3{-4.0f, 0.0f, 4.0f});
    CHECK(math::length(camera.target - camera.eye) == doctest::Approx(4.0f).epsilon(kEpsilon));
    checkVec3(math::transformPoint(camera.view(), camera.target), math::Vec3{0.0f, 0.0f, -4.0f});

    // +30도 pitch: 같은 거리에서 위를 본다.
    const renderer::CameraCreateResult pitched = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(pitched.ok());
    renderer::Camera pitchedCamera = pitched.camera;

    CHECK(pitchedCamera.rotate(0.0f, renderer::kPiRadians / 6.0f) == renderer::CameraError::None);
    CHECK(pitchedCamera.target.x == doctest::Approx(0.0f).epsilon(kEpsilon));
    CHECK(pitchedCamera.target.y == doctest::Approx(2.0f).epsilon(kEpsilon));
    CHECK(pitchedCamera.target.z == doctest::Approx(4.0f - (4.0f * 0.8660254f)).epsilon(kEpsilon));
    CHECK(math::length(pitchedCamera.target - pitchedCamera.eye) == doctest::Approx(4.0f).epsilon(kEpsilon));
    CHECK(pitchedCamera.validate().ok());
}

TEST_CASE("rotate는 pitch를 up 평행 근처로 제한한다") {
    const renderer::CameraCreateResult created = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(created.ok());
    renderer::Camera camera = created.camera;

    // 180도 pitch를 줘도 89도에서 멈춰 lookAt이 퇴화하지 않는다.
    CHECK(camera.rotate(0.0f, renderer::kPiRadians) == renderer::CameraError::None);
    CHECK(camera.validate().ok());
    CHECK(camera.target.y == doctest::Approx(4.0f * std::sin(renderer::kMaxPitchRadians)).epsilon(kEpsilon));
    CHECK(camera.target.z == doctest::Approx(4.0f - (4.0f * std::cos(renderer::kMaxPitchRadians))).epsilon(kEpsilon));
}

TEST_CASE("zoom은 FOV를 delta만큼 바꾸고 범위로 제한한다") {
    renderer::Camera camera;
    const float originalFocal = camera.projection()(0, 0);

    CHECK(camera.zoom(-0.2f) == renderer::CameraError::None);
    CHECK(camera.fovYRadians ==
          doctest::Approx(renderer::kDefaultCameraParameters.fovYRadians - 0.2f).epsilon(kEpsilon));
    // FOV가 줄면 확대된다. perspective(0, 0) = focal / aspect이므로 값이 커진다.
    CHECK(camera.projection()(0, 0) > originalFocal);

    CHECK(camera.zoom(-100.0f) == renderer::CameraError::None);
    CHECK(camera.fovYRadians == renderer::kMinZoomFieldOfViewRadians);

    CHECK(camera.zoom(100.0f) == renderer::CameraError::None);
    CHECK(camera.fovYRadians == renderer::kMaxZoomFieldOfViewRadians);

    CHECK(camera.validate().ok());
}

TEST_CASE("rotate와 zoom은 비유한 입력과 계약 위반을 거부하고 값을 유지한다") {
    renderer::Camera camera;
    const math::Vec3 originalTarget = camera.target;
    const float originalFieldOfView = camera.fovYRadians;

    CHECK(camera.rotate(std::numeric_limits<float>::quiet_NaN(), 0.0f) == renderer::CameraError::NonFiniteParameter);
    checkVec3(camera.target, originalTarget);

    CHECK(camera.zoom(std::numeric_limits<float>::infinity()) == renderer::CameraError::NonFiniteParameter);
    CHECK(camera.fovYRadians == originalFieldOfView);

    // 계약을 어긴 카메라는 회전을 거부하고 target을 바꾸지 않는다.
    camera.target = camera.eye;
    const math::Vec3 brokenTarget = camera.target;
    CHECK(camera.rotate(0.1f, 0.1f) == renderer::CameraError::DegenerateViewDirection);
    checkVec3(camera.target, brokenTarget);
}

TEST_CASE("카메라 프러스텀은 현재 view·projection으로 월드 상자를 판정한다") {
    const renderer::CameraCreateResult created = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(created.ok());

    const math::Aabb inFront{.min = {-0.5f, -0.5f, -0.5f}, .max = {0.5f, 0.5f, 0.5f}};
    CHECK(math::intersects(inFront, created.camera.frustum()));

    // 카메라를 +X로 20만큼 옮기면 같은 상자는 프러스텀 밖으로 나간다.
    renderer::Camera moved = created.camera;
    REQUIRE(moved.move(math::Vec3{20.0f, 0.0f, 0.0f}) == renderer::CameraError::None);
    CHECK_FALSE(math::intersects(inFront, moved.frustum()));
}
