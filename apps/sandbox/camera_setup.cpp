#include "camera_setup.hpp"

#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>

namespace nxt::sandbox {

namespace {

/// @brief 3-A4 카메라 측정에서 한 프레임에 적용하는 이동량이다. 월드 단위.
constexpr float kCameraMotionStep = 0.1f;

/// @brief 3-A4 카메라 측정에서 한 프레임에 적용하는 회전·FOV 변화량이다. 라디안.
constexpr float kCameraMotionDelta = 0.01f;

} // namespace

bool applyCameraOptions(engine::Engine& engine, const Options& options) {
    const bool anyCamera = options.fovSpecified || options.nearSpecified || options.farSpecified ||
                           options.cameraEyeSpecified || options.cameraTargetSpecified || options.cameraUpSpecified;
    renderer::Camera& camera = engine.camera();
    if (!anyCamera) {
        // 기본 카메라는 시선 높이가 기준면(y=0)과 같아 그리드가 한 줄로 눌린다.
        // 시작 자세를 평면 위로 올린다 (4-A5). eye를 지정하면 아래에서 덮어쓴다.
        camera.eye.y = 2.0f;
        return true;
    }

    if (options.cameraEyeSpecified) {
        camera.eye = options.cameraEye;
    } else {
        camera.eye.y = 2.0f;
    }
    if (options.cameraTargetSpecified) {
        camera.target = options.cameraTarget;
    }
    if (options.cameraUpSpecified) {
        camera.up = options.cameraUp;
    }
    if (options.fovSpecified) {
        camera.fovYRadians = options.fovYRadians;
    }
    if (options.nearSpecified) {
        camera.nearPlane = options.nearPlane;
    }
    if (options.farSpecified) {
        camera.farPlane = options.farPlane;
    }

    const renderer::CameraValidation validation = camera.validate();
    if (!validation.ok()) {
        NXT_LOG_ERROR(Renderer, None,
                      "camera rejected: error={} eye=({}, {}, {}) target=({}, {}, {}) fov={:.1f}deg near={} far={}",
                      static_cast<int>(validation.error), camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x,
                      camera.target.y, camera.target.z, camera.fovYRadians * kRadiansToDegrees, camera.nearPlane,
                      camera.farPlane);
        return false;
    }

    NXT_LOG_INFO(Renderer, None,
                 "camera applied: eye=({}, {}, {}) target=({}, {}, {}) up=({}, {}, {}) fov={:.1f}deg near={} far={}",
                 camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x, camera.target.y, camera.target.z,
                 camera.up.x, camera.up.y, camera.up.z, camera.fovYRadians * kRadiansToDegrees, camera.nearPlane,
                 camera.farPlane);
    return true;
}

void applyCameraMotion(renderer::Camera& camera, CameraMotion motion, std::size_t measuredFrame) {
    const float sign = ((measuredFrame % 2) == 0) ? 1.0f : -1.0f;

    switch (motion) {
        case CameraMotion::Move:
            (void)camera.move(math::Vec3{kCameraMotionStep * sign, 0.0f, 0.0f});
            break;
        case CameraMotion::Rotate:
            (void)camera.rotate(kCameraMotionDelta * sign, 0.0f);
            break;
        case CameraMotion::Zoom:
            (void)camera.zoom(kCameraMotionDelta * sign);
            break;
        case CameraMotion::None:
            break;
    }
}

bool applyCameraMove(engine::Engine& engine, const Options& options) {
    if (!options.cameraMoveSpecified) {
        return true;
    }

    const renderer::CameraError moveError = engine.camera().move(options.cameraMove);
    if (moveError != renderer::CameraError::None) {
        NXT_LOG_ERROR(Renderer, None, "camera move rejected: error={}", static_cast<int>(moveError));
        return false;
    }

    const renderer::Camera& camera = engine.camera();
    NXT_LOG_INFO(Renderer, None, "camera moved: eye=({}, {}, {}) target=({}, {}, {}) offset=({}, {}, {})",
                 camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x, camera.target.y, camera.target.z,
                 options.cameraMove.x, options.cameraMove.y, options.cameraMove.z);
    return true;
}

void logCameraSettings(const Options& options) {
    // 3-A4: 측정 결과 옆에 어떤 카메라 정책으로 돌았는지 남긴다.
    // 3-B4: 투영 on/off와 FOV·near·far도 같은 줄에 남겨 재현 조건을 고정한다.
    NXT_LOG_INFO(Renderer, None, "camera: motion={} fov={:.1f}deg near={} far={} features={}",
                 cameraMotionName(options.cameraMotion), options.fovYRadians * kRadiansToDegrees, options.nearPlane,
                 options.farPlane, engine::describeRenderFeatures(options.features));

    if (options.features.cameraControl) {
        NXT_LOG_INFO(Renderer, None,
                     "camera input: WASD move, Space/Shift up/down, mouse look, wheel zoom, "
                     "C capture, Esc release (speed={} units/s, sensitivity={} rad/px)",
                     options.cameraSpeed, options.cameraSensitivity);
    }
}

} // namespace nxt::sandbox
