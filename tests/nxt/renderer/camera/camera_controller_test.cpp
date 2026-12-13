#include <cmath>
#include <doctest/doctest.h>
#include <limits>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/camera/camera.hpp>
#include <nxt/renderer/camera/camera_controller.hpp>

namespace {

namespace math = ::nxt::math;
namespace renderer = ::nxt::renderer;

constexpr float kEpsilon = 1e-5f;

[[nodiscard]]
renderer::Camera makeCamera() {
    const renderer::CameraCreateResult result = renderer::createCamera(renderer::kDefaultCameraParameters);
    REQUIRE(result.ok());
    return result.camera;
}

void checkSameFloat(float actual, float expected) {
    CHECK(actual == doctest::Approx(expected).epsilon(kEpsilon));
}

} // namespace

TEST_CASE("WASD 이동은 카메라의 수평 시선과 오른쪽 축을 따른다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.forward = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.z, 2.0f);
    checkSameFloat(camera.target.z, -2.0f);

    camera = makeCamera();
    CHECK(controller.update(renderer::CameraInput{.backward = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.z, 6.0f);

    camera = makeCamera();
    CHECK(controller.update(renderer::CameraInput{.right = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.x, 2.0f);
    checkSameFloat(camera.target.x, 2.0f);

    camera = makeCamera();
    CHECK(controller.update(renderer::CameraInput{.left = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.x, -2.0f);

    CHECK(camera.validate().ok());
}

TEST_CASE("대각 이동은 정규화되어 축 이동과 같은 속도이다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.forward = true, .right = true}, 1.0f) ==
          renderer::CameraError::None);

    const math::Vec3 moved = camera.eye - math::Vec3{0.0f, 0.0f, 4.0f};
    CHECK(math::length(moved) == doctest::Approx(2.0f).epsilon(kEpsilon));
    CHECK(moved.x > 0.0f);
    CHECK(moved.z < 0.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("마우스 이동은 시선을 회전하고 거리를 유지한다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 3.0f, 0.01f};

    const float distance = math::length(camera.target - camera.eye);

    CHECK(controller.update(renderer::CameraInput{.lookDeltaX = 100.0f}, 0.0f) == renderer::CameraError::None);
    CHECK(camera.target.x > 0.0f);
    CHECK(camera.eye.x == doctest::Approx(0.0f).epsilon(kEpsilon));
    CHECK(math::length(camera.target - camera.eye) == doctest::Approx(distance).epsilon(kEpsilon));

    camera = makeCamera();
    CHECK(controller.update(renderer::CameraInput{.lookDeltaY = -100.0f}, 0.0f) == renderer::CameraError::None);
    CHECK(camera.target.y > 0.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("휠 입력은 FOV를 바꾸고 한계에서 멈춘다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 3.0f, 0.003f, 0.1f};

    const float before = camera.fovYRadians;
    CHECK(controller.update(renderer::CameraInput{.zoomDelta = 1.0f}, 0.0f) == renderer::CameraError::None);
    checkSameFloat(camera.fovYRadians, before - 0.1f);

    for (int i = 0; i < 100; ++i) {
        CHECK(controller.update(renderer::CameraInput{.zoomDelta = 1.0f}, 0.0f) == renderer::CameraError::None);
    }
    checkSameFloat(camera.fovYRadians, renderer::kMinZoomFieldOfViewRadians);

    for (int i = 0; i < 100; ++i) {
        CHECK(controller.update(renderer::CameraInput{.zoomDelta = -1.0f}, 0.0f) == renderer::CameraError::None);
    }
    checkSameFloat(camera.fovYRadians, renderer::kMaxZoomFieldOfViewRadians);
    CHECK(camera.validate().ok());
}

TEST_CASE("비유한 회전 입력은 거부되고 카메라는 바뀌지 않는다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera};

    const renderer::CameraParameters before = camera.parameters();
    const renderer::CameraInput input{.lookDeltaX = std::numeric_limits<float>::quiet_NaN()};

    CHECK(controller.update(input, 0.016f) == renderer::CameraError::NonFiniteParameter);

    checkSameFloat(camera.eye.x, before.eye.x);
    checkSameFloat(camera.eye.y, before.eye.y);
    checkSameFloat(camera.eye.z, before.eye.z);
    checkSameFloat(camera.target.x, before.target.x);
    checkSameFloat(camera.target.y, before.target.y);
    checkSameFloat(camera.target.z, before.target.z);
    checkSameFloat(camera.fovYRadians, before.fovYRadians);
}

TEST_CASE("비유한 시간은 이동만 건너뛰고 회전은 적용한다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera};

    CHECK(controller.update(renderer::CameraInput{.forward = true}, std::numeric_limits<float>::quiet_NaN()) ==
          renderer::CameraError::None);
    checkSameFloat(camera.eye.z, 4.0f);

    CHECK(controller.update(renderer::CameraInput{.lookDeltaX = 10.0f}, 0.0f) == renderer::CameraError::None);
    CHECK(camera.target.x > 0.0f);
}

TEST_CASE("0 이하 시간은 이동을 멈춘다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.forward = true}, 0.0f) == renderer::CameraError::None);
    CHECK(controller.update(renderer::CameraInput{.forward = true}, -1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.z, 4.0f);
}
