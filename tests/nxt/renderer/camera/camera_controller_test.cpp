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

TEST_CASE("W는 피치만큼 상승하며 시선 방향으로 전진한다.") {
    renderer::Camera camera = makeCamera();
    REQUIRE(camera.rotate(0.0f, 0.5f) == renderer::CameraError::None);
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.forward = true}, 1.0f) == renderer::CameraError::None);
    // 회전 뒤 target은 eye + 4 * (0, sin0.5, -cos0.5)이고, 이동은 2 * 같은 방향이다.
    checkSameFloat(camera.eye.y, 2.0f * std::sin(0.5f));
    checkSameFloat(camera.eye.z, 4.0f - 2.0f * std::cos(0.5f));
    checkSameFloat(camera.target.y, 6.0f * std::sin(0.5f));
    CHECK(camera.validate().ok());
}

TEST_CASE("Space/Shift는 카메라 up 축으로 상승·하강한다.") {
    renderer::Camera camera = makeCamera();
    REQUIRE(camera.rotate(0.0f, 0.5f) == renderer::CameraError::None);
    renderer::CameraController controller{camera, 2.0f};

    const math::Vec3 ascendTargetBefore = camera.target;
    CHECK(controller.update(renderer::CameraInput{.ascend = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.y, 2.0f);
    checkSameFloat(camera.eye.z, 4.0f);
    checkSameFloat(camera.target.y, ascendTargetBefore.y + 2.0f);
    CHECK(camera.validate().ok());

    camera = makeCamera();
    REQUIRE(camera.rotate(0.0f, 0.5f) == renderer::CameraError::None);
    const math::Vec3 descendTargetBefore = camera.target;
    CHECK(controller.update(renderer::CameraInput{.descend = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.y, -2.0f);
    checkSameFloat(camera.eye.z, 4.0f);
    checkSameFloat(camera.target.y, descendTargetBefore.y - 2.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("수직 이동도 대각 이동 정규화에 포함된다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.forward = true, .ascend = true}, 1.0f) ==
          renderer::CameraError::None);

    const math::Vec3 moved = camera.eye - math::Vec3{0.0f, 0.0f, 4.0f};
    CHECK(math::length(moved) == doctest::Approx(2.0f).epsilon(kEpsilon));
    CHECK(moved.y > 0.0f);
    CHECK(moved.z < 0.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("Space와 Shift를 함께 누르면 수직 이동이 상쇄된다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.ascend = true, .descend = true}, 1.0f) ==
          renderer::CameraError::None);
    checkSameFloat(camera.eye.x, 0.0f);
    checkSameFloat(camera.eye.y, 0.0f);
    checkSameFloat(camera.eye.z, 4.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("피치 중에도 A/D는 수평 오른쪽 축으로 평행 이동한다.") {
    renderer::Camera camera = makeCamera();
    REQUIRE(camera.rotate(0.0f, 0.5f) == renderer::CameraError::None);
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.right = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.x, 2.0f);
    checkSameFloat(camera.eye.y, 0.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("대각 이동은 정규화되어 축 이동과 같은 속도이다.") {
    renderer::Camera camera = makeCamera();
    REQUIRE(camera.rotate(0.0f, 0.5f) == renderer::CameraError::None);
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.forward = true, .right = true}, 1.0f) ==
          renderer::CameraError::None);

    const math::Vec3 moved = camera.eye - math::Vec3{0.0f, 0.0f, 4.0f};
    CHECK(math::length(moved) == doctest::Approx(2.0f).epsilon(kEpsilon));
    CHECK(moved.x > 0.0f);
    CHECK(moved.y > 0.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("마우스 이동은 시선을 회전하고 거리를 유지한다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 3.0f, 0.003f};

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

TEST_CASE("큰 마우스 입력도 pitch 89도에서 멈추고 Roll은 고정된다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera};

    CHECK(controller.update(renderer::CameraInput{.lookDeltaY = -100000.0f}, 0.0f) == renderer::CameraError::None);

    const math::Vec3 forward = math::normalized(camera.target - camera.eye);
    CHECK(forward.y == doctest::Approx(std::sin(renderer::kMaxPitchRadians)).epsilon(1e-3f));
    checkSameFloat(camera.up.x, 0.0f);
    checkSameFloat(camera.up.y, 1.0f);
    checkSameFloat(camera.up.z, 0.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("팬은 시선을 유지한 채 화면을 잡고 끄는 방향으로 평행 이동한다.") {
    renderer::Camera camera = makeCamera();
    // 거리 4, 팬 감도 0.25이면 픽셀당 1 월드 단위이다.
    renderer::CameraController controller{camera, 3.0f, 0.003f, 0.25f};

    CHECK(controller.update(renderer::CameraInput{.panDeltaX = 2.0f, .panDeltaY = 3.0f}, 0.0f) ==
          renderer::CameraError::None);
    // 오른쪽으로 끌면 카메라는 왼쪽으로, 아래로 끌면 카메라는 위로 간다.
    checkSameFloat(camera.eye.x, -2.0f);
    checkSameFloat(camera.eye.y, 3.0f);
    checkSameFloat(camera.target.x, -2.0f);
    checkSameFloat(camera.target.y, 3.0f);
    checkSameFloat(camera.target.z - camera.eye.z, -4.0f);
    CHECK(camera.validate().ok());
}

TEST_CASE("회전 델타가 있으면 팬을 적용하지 않는다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 3.0f, 0.003f, 0.25f};

    CHECK(controller.update(renderer::CameraInput{.lookDeltaX = 100.0f, .panDeltaX = 100.0f}, 0.0f) ==
          renderer::CameraError::None);
    checkSameFloat(camera.eye.x, 0.0f);
    checkSameFloat(camera.eye.y, 0.0f);
    checkSameFloat(camera.eye.z, 4.0f);
    CHECK(camera.target.x > 0.0f);
}

TEST_CASE("휠 돌리는 시선 방향으로 이동하고 FOV는 바꾸지 않는다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 3.0f};
    const float fovBefore = camera.fovYRadians;

    CHECK(controller.update(renderer::CameraInput{.dollyDelta = 2.0f}, 0.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.z, 2.5f);
    checkSameFloat(camera.target.z, -1.5f);
    checkSameFloat(camera.fovYRadians, fovBefore);
    CHECK(camera.validate().ok());
}

TEST_CASE("속도 조정은 배율을 바꾸고 이동 거리에 반영된다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.speedAdjustDelta = 2.0f}, 0.0f) == renderer::CameraError::None);
    checkSameFloat(controller.speedMultiplier(), 1.5625f);

    CHECK(controller.update(renderer::CameraInput{.forward = true}, 1.0f) == renderer::CameraError::None);
    checkSameFloat(camera.eye.z, 4.0f - 2.0f * 1.5625f);
}

TEST_CASE("속도 배율 리셋은 1.0으로 되돌린다 (4-A5 R 키).") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    CHECK(controller.update(renderer::CameraInput{.speedAdjustDelta = 2.0f}, 0.0f) == renderer::CameraError::None);
    checkSameFloat(controller.speedMultiplier(), 1.5625f);

    controller.resetSpeedMultiplier();
    checkSameFloat(controller.speedMultiplier(), 1.0f);
}

TEST_CASE("속도 배율은 상한과 하한에서 멈춘다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 2.0f};

    for (int i = 0; i < 100; ++i) {
        CHECK(controller.update(renderer::CameraInput{.speedAdjustDelta = 1.0f}, 0.0f) == renderer::CameraError::None);
    }
    checkSameFloat(controller.speedMultiplier(), renderer::CameraController::kMaxSpeedMultiplier);

    for (int i = 0; i < 200; ++i) {
        CHECK(controller.update(renderer::CameraInput{.speedAdjustDelta = -1.0f}, 0.0f) == renderer::CameraError::None);
    }
    checkSameFloat(controller.speedMultiplier(), renderer::CameraController::kMinSpeedMultiplier);
}

TEST_CASE("속도 조정이 있으면 같은 프레임의 돌리를 적용하지 않는다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera, 3.0f};

    CHECK(controller.update(renderer::CameraInput{.dollyDelta = 2.0f, .speedAdjustDelta = 1.0f}, 0.0f) ==
          renderer::CameraError::None);
    checkSameFloat(controller.speedMultiplier(), 1.25f);
    checkSameFloat(camera.eye.z, 4.0f);
}

TEST_CASE("비유한 속도 조정은 무시되고 배율은 유지된다.") {
    renderer::Camera camera = makeCamera();
    renderer::CameraController controller{camera};

    const renderer::CameraInput input{.speedAdjustDelta = std::numeric_limits<float>::quiet_NaN()};
    CHECK(controller.update(input, 0.0f) == renderer::CameraError::None);
    checkSameFloat(controller.speedMultiplier(), 1.0f);
    checkSameFloat(camera.eye.z, 4.0f);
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
