#include <algorithm>
#include <cmath>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <optional>

namespace nxt::engine {

namespace {

/// @brief 입력 dt 상한이다. 최소화·일시 정지 뒤 복귀할 때 카메라가 튀지 않게 한다.
constexpr float kMaxInputDeltaSeconds = 0.1f;

/// @brief Window의 입력 상태를 Free Fly 카메라 입력으로 번역한다.
///
/// 마우스 델타의 소유자는 버튼 조합으로 정한다. 캡처 중이거나 우클릭을
/// 누르고 있으면 회전이 델타를 가져가고, 우클릭 없이 중클릭만 누른 경우에만
/// 팬이 가져간다. 휠도 여기서 나눈다. 우클릭 중 휠은 속도 조정으로,
/// 그 외는 돌리 이동으로 들어간다.
[[nodiscard]]
renderer::CameraInput makeCameraInput(const platform::input::InputState& state, bool captured) noexcept {
    const bool rightDown = state.down(platform::input::MouseButton::Right);
    const bool middleDown = state.down(platform::input::MouseButton::Middle);
    const bool lookActive = captured || rightDown;
    const bool panActive = !lookActive && middleDown;

    return renderer::CameraInput{
        .forward = state.down(platform::input::Key::W),
        .backward = state.down(platform::input::Key::S),
        .left = state.down(platform::input::Key::A),
        .right = state.down(platform::input::Key::D),
        .ascend = state.down(platform::input::Key::Space),
        .descend = state.down(platform::input::Key::Shift),
        .lookDeltaX = lookActive ? state.mouseDeltaX : 0.0f,
        .lookDeltaY = lookActive ? state.mouseDeltaY : 0.0f,
        .panDeltaX = panActive ? state.mouseDeltaX : 0.0f,
        .panDeltaY = panActive ? state.mouseDeltaY : 0.0f,
        .dollyDelta = rightDown ? 0.0f : state.wheelDelta,
        .speedAdjustDelta = rightDown ? state.wheelDelta : 0.0f,
    };
}

/// @brief 마우스 NDC 위치에서 월드 공간 선택 광선 방향을 만든다.
[[nodiscard]]
math::Vec3 pickDirection(const renderer::Camera& camera, float ndcX, float ndcY) noexcept {
    const math::Vec3 offset = camera.target - camera.eye;
    const float offsetLengthSquared = math::lengthSquared(offset);
    const float upLengthSquared = math::lengthSquared(camera.up);
    if ((offsetLengthSquared <= renderer::kMinViewDistanceSquared) ||
        (upLengthSquared <= renderer::kMinUpOrthogonalitySquared)) {
        return {};
    }

    const math::Vec3 forward = math::normalized(offset);
    const math::Vec3 upUnit = math::normalized(camera.up);
    const math::Vec3 rightRaw = math::cross(forward, upUnit);
    if (math::lengthSquared(rightRaw) <= renderer::kMinUpOrthogonalitySquared) {
        return {};
    }
    const math::Vec3 right = math::normalized(rightRaw);
    const math::Vec3 trueUp = math::cross(right, forward);
    const float tanHalfFov = std::tan(camera.fovYRadians * 0.5f);
    const math::Vec3 direction =
        forward + (right * (ndcX * tanHalfFov * camera.aspect)) + (trueUp * (ndcY * tanHalfFov));
    return math::normalized(direction);
}

/// @brief 선택 광선이 맞는 월드 오브젝트 중 가장 가까운 것을 찾는다.
struct PickHit {
    std::size_t index{0};
    float distance{0.0f};
};

[[nodiscard]]
std::optional<PickHit> pickObject(const renderer::World& world, const math::Vec3& origin,
                                  const math::Vec3& direction) noexcept {
    if (math::lengthSquared(direction) == 0.0f) {
        return std::nullopt;
    }

    std::optional<PickHit> best;
    const std::span<const renderer::SceneProxy> objects = world.objects();
    for (std::size_t index = 0; index < objects.size(); ++index) {
        if (objects[index].space != renderer::ObjectSpace::World) {
            continue;
        }
        const std::optional<float> hit = math::rayIntersect(objects[index].bounds, origin, direction);
        if (!hit.has_value()) {
            continue;
        }
        if (!best.has_value() || (*hit < best->distance)) {
            best = PickHit{.index = index, .distance = *hit};
        }
    }
    return best;
}


} // namespace

void Engine::handleEnvironmentKeys(const platform::input::InputState& state) noexcept {
    // 시작 자세는 첫 프레임에 한 번 찍는다. CLI로 정한 위치(--camera-eye 등) 포함이다.
    if (!initialCamera_.has_value()) {
        initialCamera_ = camera_.parameters();
    }

    if (state.pressed(platform::input::Key::Digit1)) {
        gridEnabled_ = !gridEnabled_;
        NXT_LOG_INFO(Engine, None, "environment: grid={}", gridEnabled_ ? "on" : "off");
    }
    if (state.pressed(platform::input::Key::Digit2)) {
        if (features_.ibl) {
            switch (skyboxMode_) {
                case renderer::SkyboxMode::Procedural:
                    skyboxMode_ = renderer::SkyboxMode::Cubemap;
                    break;
                case renderer::SkyboxMode::Cubemap:
                    skyboxMode_ = renderer::SkyboxMode::Off;
                    break;
                case renderer::SkyboxMode::Off:
                    skyboxMode_ = renderer::SkyboxMode::Procedural;
                    break;
            }
        } else {
            skyboxMode_ = (skyboxMode_ == renderer::SkyboxMode::Off) ? renderer::SkyboxMode::Procedural
                                                                     : renderer::SkyboxMode::Off;
        }
        NXT_LOG_INFO(Engine, None, "environment: skybox={}", renderer::skyboxModeName(skyboxMode_));
    }
    if (state.pressed(platform::input::Key::Digit3)) {
        const auto next = static_cast<int>(environmentPreset_) + 1;
        environmentPreset_ = static_cast<renderer::EnvironmentPreset>(next % 3);
        NXT_LOG_INFO(Engine, None, "environment: env={}", renderer::environmentPresetName(environmentPreset_));
    }
    if (state.pressed(platform::input::Key::Digit4)) {
        // 6-C3: 전송 함수 변경은 예산 안에서 LUT를 다시 올려 완료 프레임부터 외관이 바뀐다.
        const auto next = (static_cast<int>(volumeTransferPreset_) + 1) %
                          static_cast<int>(renderer::kTransferFunctionPresetCount);
        const auto preset = static_cast<renderer::VolumeTransferPreset>(next);
        const renderer::TransferFunctionError error = setTransferFunctionPreset(preset);
        if (error.ok()) {
            NXT_LOG_INFO(Engine, None, "volume: tf={} state=queued", renderer::volumeTransferPresetName(preset));
        } else {
            NXT_LOG_WARN(Engine, None, "volume: tf={} rejected error={}",
                         renderer::volumeTransferPresetName(preset), renderer::toString(error.code));
        }
    }
    if (state.pressed(platform::input::Key::Home)) {
        camera_.eye = {0.0f, 3.0f, 10.0f};
        camera_.target = {0.0f, 0.0f, 0.0f};
        camera_.up = {0.0f, 1.0f, 0.0f};
        NXT_LOG_INFO(Engine, None, "camera framed (Home)");
    }
    if (state.pressed(platform::input::Key::R) && initialCamera_.has_value()) {
        camera_.eye = initialCamera_->eye;
        camera_.target = initialCamera_->target;
        camera_.up = initialCamera_->up;
        if (cameraController_) {
            cameraController_->resetSpeedMultiplier();
        }
        NXT_LOG_INFO(Engine, None, "camera reset (R): speed=1.0x");
    }
}

void Engine::handleFrameInput(const platform::input::InputState& state) {
    // 4-A5: 환경 단축키는 카메라 컨트롤러 유무와 무관하게 처리한다. WASD·마우스
    // 입력(CameraController)과 분리된 자리다.
    handleEnvironmentKeys(state);

    // 3-A5: 렌더 직전에 입력을 반영한다. recordFrame()이 이 카메라로 view와
    // projection을 계산하므로 같은 프레임에 반영된다.
    if (cameraController_) {
        const float deltaSeconds =
            std::min(static_cast<float>(inputTimer_.elapsedMs()) / 1000.0f, kMaxInputDeltaSeconds);
        inputTimer_.reset();

        // C는 캡처 토글, Esc는 해제다. 캡처 중에는 기존 상대 포인터 룩을 쓴다.
        if (state.pressed(platform::input::Key::C)) {
            window_->setCursorCaptured(!window_->isCursorCaptured());
            NXT_LOG_INFO(Engine, None, "camera capture toggled: {}", window_->isCursorCaptured());
        }
        if (state.pressed(platform::input::Key::Escape)) {
            window_->setCursorCaptured(false);
            NXT_LOG_INFO(Engine, None, "camera capture released via Escape");
        }

        // 좌클릭은 선택 전용이다. 누른 위치의 NDC로 광선을 만들고 가장 가까운
        // 월드 오브젝트를 고른다. 빈 곳을 누르면 선택을 지운다.
        if (state.pressed(platform::input::MouseButton::Left)) {
            const math::Vec3 direction = pickDirection(camera_, state.mouseNdcX, state.mouseNdcY);
            const std::optional<PickHit> hit = pickObject(world_, camera_.eye, direction);
            if (hit.has_value()) {
                selectedObject_ = hit->index;
                NXT_LOG_INFO(Engine, None, "object selected: index={} distance={}", hit->index, hit->distance);
            } else {
                selectedObject_.reset();
                NXT_LOG_INFO(Engine, None, "object selection cleared");
            }
        }

        renderer::CameraInput cameraInput = makeCameraInput(state, window_->isCursorCaptured());

        const float speedMultiplierBefore = cameraController_->speedMultiplier();
        const renderer::CameraError error = cameraController_->update(cameraInput, deltaSeconds);
        if (cameraController_->speedMultiplier() != speedMultiplierBefore) {
            NXT_LOG_INFO(Engine, None, "camera speed multiplier: {}x", cameraController_->speedMultiplier());
        }
        if (error != renderer::CameraError::None) {
            NXT_LOG_DEBUG(Engine, None, "camera input rejected: error={}", static_cast<int>(error));
        }
    }
}

} // namespace nxt::engine
