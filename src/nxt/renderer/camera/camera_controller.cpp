#include <cmath>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/camera/camera_controller.hpp>

namespace nxt::renderer {

namespace {

/// @brief 방향 벡터 길이의 제곱이 이 값 이하면 퇴화로 본다.
constexpr float kMinDirectionLengthSquared = 1e-12f;

/// @brief 음수·비유한 값을 기본값으로 바꾼다.
[[nodiscard]]
float nonNegativeOr(float value, float fallback) noexcept {
    return (std::isfinite(value) && (value >= 0.0f)) ? value : fallback;
}

} // namespace

CameraController::CameraController(Camera& camera, float moveSpeed, float lookSensitivity,
                                   float zoomSensitivity) noexcept
    : camera_{camera},
      moveSpeed_{nonNegativeOr(moveSpeed, kDefaultMoveSpeed)},
      lookSensitivity_{nonNegativeOr(lookSensitivity, kDefaultLookSensitivity)},
      zoomSensitivity_{nonNegativeOr(zoomSensitivity, kDefaultZoomSensitivity)} {}

CameraError CameraController::update(const CameraInput& input, float deltaSeconds) noexcept {
    CameraError firstError = CameraError::None;
    const auto record = [&firstError](CameraError error) noexcept {
        if ((firstError == CameraError::None) && (error != CameraError::None)) {
            firstError = error;
        }
    };

    // 1. 회전. 마우스를 오른쪽/위로 움직이면 그쪽을 본다.
    if ((input.lookDeltaX != 0.0f) || (input.lookDeltaY != 0.0f)) {
        record(camera_.rotate(-input.lookDeltaX * lookSensitivity_, -input.lookDeltaY * lookSensitivity_));
    }

    // 2. 이동. 회전이 끝난 시선의 수평 성분과 그 오른쪽 축을 쓴다.
    const float moveDelta = (std::isfinite(deltaSeconds) && (deltaSeconds > 0.0f)) ? deltaSeconds : 0.0f;
    const float forwardAmount = (input.forward ? 1.0f : 0.0f) - (input.backward ? 1.0f : 0.0f);
    const float rightAmount = (input.right ? 1.0f : 0.0f) - (input.left ? 1.0f : 0.0f);
    if ((moveDelta > 0.0f) && ((forwardAmount != 0.0f) || (rightAmount != 0.0f))) {
        const math::Vec3 forward = camera_.target - camera_.eye;
        const math::Vec3 flatForward{forward.x, 0.0f, forward.z};
        const float flatLengthSquared = math::lengthSquared(flatForward);
        if (flatLengthSquared > kMinDirectionLengthSquared) {
            const math::Vec3 unitForward = flatForward / std::sqrt(flatLengthSquared);
            const math::Vec3 unitRight = math::cross(unitForward, math::Vec3{0.0f, 1.0f, 0.0f});
            const math::Vec3 direction = (unitForward * forwardAmount) + (unitRight * rightAmount);
            const float directionLengthSquared = math::lengthSquared(direction);
            if (directionLengthSquared > kMinDirectionLengthSquared) {
                const float distance = moveSpeed_ * moveDelta / std::sqrt(directionLengthSquared);
                record(camera_.move(direction * distance));
            }
        }
    }

    // 3. 줌. 휠을 위로 굴리면 FOV를 줄여 확대한다.
    if (input.zoomDelta != 0.0f) {
        record(camera_.zoom(-input.zoomDelta * zoomSensitivity_));
    }

    return firstError;
}

} // namespace nxt::renderer
