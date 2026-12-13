#include <algorithm>
#include <cmath>
#include <nxt/renderer/camera/camera.hpp>

namespace nxt::renderer {

CameraValidation validateCameraParameters(const CameraParameters& parameters) noexcept {
    if (!detail::isFinite(parameters.eye) || !detail::isFinite(parameters.target) || !detail::isFinite(parameters.up) ||
        !std::isfinite(parameters.fovYRadians) || !std::isfinite(parameters.aspect) ||
        !std::isfinite(parameters.nearPlane) || !std::isfinite(parameters.farPlane)) {
        return {CameraError::NonFiniteParameter};
    }

    // 투영 파라미터 규칙은 Projection 계약 한 곳에 둔다. 검사 순서와 오류 이름은
    // 3-A1 그대로이며, ProjectionError를 CameraError로 옮겨 기존 호출자 계약을 지킨다.
    const ProjectionValidation projectionValidation = validateProjectionParameters(
        ProjectionParameters{parameters.fovYRadians, parameters.aspect, parameters.nearPlane, parameters.farPlane});
    if (!projectionValidation.ok()) {
        return {detail::toCameraError(projectionValidation.error)};
    }

    // 3-A1의 시선·up 퇴화 규칙은 투영 규칙 뒤에 남는다. 3-B1이 투영 검증만
    // Projection 계약으로 옮기면서 이 두 검사를 빠뜨리면, lookAt()이 0으로 나누는
    // 카메라가 validate()를 통과한다.
    const math::Vec3 forward = parameters.target - parameters.eye;
    const float forwardLengthSquared = math::lengthSquared(forward);
    if (!(forwardLengthSquared > kMinViewDistanceSquared)) {
        return {CameraError::DegenerateViewDirection};
    }

    const float upLengthSquared = math::lengthSquared(parameters.up);
    if (!(upLengthSquared > 0.0f)) {
        return {CameraError::DegenerateUpVector};
    }

    const math::Vec3 unitForward = forward / std::sqrt(forwardLengthSquared);
    const math::Vec3 unitUp = parameters.up / std::sqrt(upLengthSquared);
    if (!(math::lengthSquared(math::cross(unitForward, unitUp)) > kMinUpOrthogonalitySquared)) {
        return {CameraError::DegenerateUpVector};
    }

    return {};
}

CameraParameters Camera::parameters() const noexcept {
    return CameraParameters{eye, target, up, fovYRadians, aspect, nearPlane, farPlane};
}

CameraValidation Camera::validate() const noexcept {
    return validateCameraParameters(parameters());
}

CameraError Camera::setAspect(float value) noexcept {
    if (!std::isfinite(value)) {
        return CameraError::NonFiniteParameter;
    }
    if (!(value > 0.0f)) {
        return CameraError::InvalidAspect;
    }
    aspect = value;
    return CameraError::None;
}

CameraError Camera::move(const math::Vec3& offset) noexcept {
    if (!detail::isFinite(offset)) {
        return CameraError::NonFiniteParameter;
    }

    CameraParameters next = parameters();
    next.eye = eye + offset;
    next.target = target + offset;

    const CameraValidation validation = validateCameraParameters(next);
    if (!validation.ok()) {
        return validation.error;
    }

    eye = next.eye;
    target = next.target;
    return CameraError::None;
}

CameraError Camera::rotate(float yawRadians, float pitchRadians) noexcept {
    if (!std::isfinite(yawRadians) || !std::isfinite(pitchRadians)) {
        return CameraError::NonFiniteParameter;
    }

    const CameraValidation current = validate();
    if (!current.ok()) {
        return current.error;
    }

    const math::Vec3 offset = target - eye;
    const float distance = math::length(offset);
    const math::Vec3 upAxis = up / math::length(up);

    math::Vec3 forward = detail::rotateAroundAxis(offset / distance, upAxis, yawRadians);

    math::Vec3 right = math::cross(forward, upAxis);
    const float rightLengthSquared = math::lengthSquared(right);
    if (!(rightLengthSquared > kMinUpOrthogonalitySquared)) {
        return CameraError::DegenerateUpVector;
    }
    right = right / std::sqrt(rightLengthSquared);

    // 현재 고도에 요청한 pitch를 더한 뒤 한계로 자른다. 큰 pitch 한 번으로도
    // 시선이 up과 평행해지지 않게 하는 것이 목적이다.
    const float elevation = std::asin(std::clamp(math::dot(forward, upAxis), -1.0f, 1.0f));
    const float limitedElevation = std::clamp(elevation + pitchRadians, -kMaxPitchRadians, kMaxPitchRadians);
    forward = detail::rotateAroundAxis(forward, right, limitedElevation - elevation);

    CameraParameters next = parameters();
    next.target = eye + (forward * distance);

    const CameraValidation validation = validateCameraParameters(next);
    if (!validation.ok()) {
        return validation.error;
    }

    target = next.target;
    return CameraError::None;
}

CameraError Camera::zoom(float deltaRadians) noexcept {
    if (!std::isfinite(deltaRadians)) {
        return CameraError::NonFiniteParameter;
    }

    CameraParameters next = parameters();
    next.fovYRadians = std::clamp(fovYRadians + deltaRadians, kMinZoomFieldOfViewRadians, kMaxZoomFieldOfViewRadians);

    const CameraValidation validation = validateCameraParameters(next);
    if (!validation.ok()) {
        return validation.error;
    }

    fovYRadians = next.fovYRadians;
    return CameraError::None;
}

math::Mat4 Camera::view() const noexcept {
    return math::lookAt(eye, target, up);
}

math::Mat4 Camera::projection() const noexcept {
    return Projection{fovYRadians, aspect, nearPlane, farPlane}.matrix();
}

math::Mat4 Camera::viewProjection() const noexcept {
    return projection() * view();
}

math::Frustum Camera::frustum() const noexcept {
    return math::Frustum::fromViewProjection(viewProjection());
}

CameraError setAspectFromSize(Camera& camera, std::uint32_t width, std::uint32_t height) noexcept {
    if ((width == 0) || (height == 0)) {
        return CameraError::InvalidAspect;
    }
    return camera.setAspect(static_cast<float>(width) / static_cast<float>(height));
}

CameraCreateResult createCamera(const CameraParameters& parameters) noexcept {
    const CameraValidation validation = validateCameraParameters(parameters);
    if (!validation.ok()) {
        CameraCreateResult failed;
        failed.error = validation.error;
        return failed;
    }

    return CameraCreateResult{
        .error = CameraError::None,
        .camera =
            Camera{
                .eye = parameters.eye,
                .target = parameters.target,
                .up = parameters.up,
                .fovYRadians = parameters.fovYRadians,
                .aspect = parameters.aspect,
                .nearPlane = parameters.nearPlane,
                .farPlane = parameters.farPlane,
            },
    };
}

} // namespace nxt::renderer
