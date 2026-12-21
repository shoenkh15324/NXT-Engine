#include <algorithm>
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
                                   float panSensitivity) noexcept
    : camera_{camera},
      moveSpeed_{nonNegativeOr(moveSpeed, kDefaultMoveSpeed)},
      lookSensitivity_{nonNegativeOr(lookSensitivity, kDefaultLookSensitivity)},
      panSensitivity_{nonNegativeOr(panSensitivity, kDefaultPanSensitivity)} {}

float CameraController::speedMultiplier() const noexcept {
    return speedMultiplier_;
}

void CameraController::resetSpeedMultiplier() noexcept {
    speedMultiplier_ = 1.0f;
}

CameraError CameraController::update(const CameraInput& input, float deltaSeconds) noexcept {
    CameraError firstError = CameraError::None;
    const auto record = [&firstError](CameraError error) noexcept {
        if ((firstError == CameraError::None) && (error != CameraError::None)) {
            firstError = error;
        }
    };

    // 1. 회전. 마우스를 오른쪽/위로 움직이면 그쪽을 본다.
    //    pitch ±89° 제한과 Roll 고정은 Camera::rotate()가 보장한다.
    const bool lookActive = (input.lookDeltaX != 0.0f) || (input.lookDeltaY != 0.0f);
    if (lookActive) {
        record(camera_.rotate(-input.lookDeltaX * lookSensitivity_, -input.lookDeltaY * lookSensitivity_));
    }

    // 회전 뒤 시선으로 평행 이동 축을 만든다. forward는 피치를 포함한 실제 시선,
    // right는 forward와 up의 외적, trueUp은 화면 위쪽 축이다.
    const math::Vec3 viewOffset = camera_.target - camera_.eye;
    const float viewLengthSquared = math::lengthSquared(viewOffset);
    const float upLengthSquared = math::lengthSquared(camera_.up);
    bool basisOk = (viewLengthSquared > kMinDirectionLengthSquared) && (upLengthSquared > kMinDirectionLengthSquared);

    math::Vec3 upUnit{};
    math::Vec3 forward{};
    math::Vec3 right{};
    math::Vec3 trueUp{};
    if (basisOk) {
        upUnit = camera_.up / std::sqrt(upLengthSquared);
        forward = viewOffset / std::sqrt(viewLengthSquared);
        const math::Vec3 rightRaw = math::cross(forward, upUnit);
        const float rightLengthSquared = math::lengthSquared(rightRaw);
        if (rightLengthSquared > kMinDirectionLengthSquared) {
            right = rightRaw / std::sqrt(rightLengthSquared);
            trueUp = math::cross(right, forward);
        } else {
            basisOk = false;
        }
    }

    const float effectiveSpeed = moveSpeed_ * speedMultiplier_;

    // 2. 팬. 회전이 있는 프레임에는 적용하지 않는다(우클릭 우선).
    //    부호는 화면을 잡고 끄는 방식이다. 오른쪽으로 끌면 카메라가 왼쪽으로
    //    가서 월드 이미지가 마우스를 따라 오른쪽으로 붙고, 아래로 끌면 위로 간다.
    if (basisOk && !lookActive && ((input.panDeltaX != 0.0f) || (input.panDeltaY != 0.0f))) {
        const float viewDistance = std::sqrt(viewLengthSquared);
        const float perPixel = viewDistance * panSensitivity_;
        const math::Vec3 panOffset = ((right * (-input.panDeltaX)) + (trueUp * input.panDeltaY)) * perPixel;
        record(camera_.move(panOffset));
    }

    // 3. 속도 조정 또는 돌리. 속도 조정이 있으면 돌리는 그 프레임에 적용하지 않는다.
    if (std::isfinite(input.speedAdjustDelta) && (input.speedAdjustDelta != 0.0f)) {
        const float factor = std::pow(kSpeedAdjustmentFactor, input.speedAdjustDelta);
        if (std::isfinite(factor) && (factor > 0.0f)) {
            speedMultiplier_ = std::clamp(speedMultiplier_ * factor, kMinSpeedMultiplier, kMaxSpeedMultiplier);
        }
    } else if (basisOk && std::isfinite(input.dollyDelta) && (input.dollyDelta != 0.0f)) {
        record(camera_.move(forward * (input.dollyDelta * effectiveSpeed * kWheelMoveSeconds)));
    }

    // 4. WASD·Space/Shift 이동. 실제 시선 방향, 오른쪽 축, 카메라 up 축을 쓴다.
    const float moveDelta = (std::isfinite(deltaSeconds) && (deltaSeconds > 0.0f)) ? deltaSeconds : 0.0f;
    const float forwardAmount = (input.forward ? 1.0f : 0.0f) - (input.backward ? 1.0f : 0.0f);
    const float rightAmount = (input.right ? 1.0f : 0.0f) - (input.left ? 1.0f : 0.0f);
    const float verticalAmount = (input.ascend ? 1.0f : 0.0f) - (input.descend ? 1.0f : 0.0f);
    if (basisOk && (moveDelta > 0.0f) &&
        ((forwardAmount != 0.0f) || (rightAmount != 0.0f) || (verticalAmount != 0.0f))) {
        const math::Vec3 direction =
            (forward * forwardAmount) + (right * rightAmount) + (upUnit * verticalAmount);
        const float directionLengthSquared = math::lengthSquared(direction);
        if (directionLengthSquared > kMinDirectionLengthSquared) {
            const float distance = effectiveSpeed * moveDelta / std::sqrt(directionLengthSquared);
            record(camera_.move(direction * distance));
        }
    }

    return firstError;
}

} // namespace nxt::renderer
