#pragma once

#include <cmath>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/camera/camera.hpp>

namespace nxt::renderer {

/**
 * @brief 한 프레임의 Free Fly 카메라 입력이다.
 *
 * platform 타입을 모르는 값 구조체다. Engine이 Window의 입력 상태를 이 값으로
 * 번역해 CameraController에 넘긴다. 휠은 여기까지 오기 전에 엔진이 나눈다.
 * 우클릭을 누른 휠은 speedAdjustDelta로, 나머지 휠은 dollyDelta로 들어온다.
 */
struct CameraInput {
    bool forward{false};          ///< W. 시선 방향 전진.
    bool backward{false};         ///< S. 시선 방향 후진.
    bool left{false};             ///< A. 카메라 기준 왼쪽.
    bool right{false};            ///< D. 카메라 기준 오른쪽.
    bool ascend{false};           ///< Space. 카메라 up 방향 상승.
    bool descend{false};          ///< Shift. 카메라 up 방향 하강.
    float lookDeltaX{0.0f};       ///< 회전용 마우스 가로 이동. 논리 픽셀. 오른쪽이 양수.
    float lookDeltaY{0.0f};       ///< 회전용 마우스 세로 이동. 논리 픽셀. 아래가 양수.
    float panDeltaX{0.0f};        ///< 팬용 마우스 가로 이동. 논리 픽셀. 오른쪽이 양수.
    float panDeltaY{0.0f};        ///< 팬용 마우스 세로 이동. 논리 픽셀. 아래가 양수.
    float dollyDelta{0.0f};       ///< 휠 노치. 위로 굴리면 양수이며 시선 방향 전진이다.
    float speedAdjustDelta{0.0f}; ///< 우클릭 휠 노치. 양수면 이동 속도를 키운다.
};

/**
 * @brief 키보드·마우스 입력을 Free Fly 카메라 조작으로 옮긴다.
 *
 * W/S는 수평면이 아닌 실제 시선 방향으로 움직인다. A/D는 시선과 up에서 만든
 * 오른쪽 축으로, Space/Shift는 카메라 up 축으로 상승·하강한다. 회전은 따라오는
 * Mouse Delta에 감도를 곱하고, pitch는 Camera::rotate()의 ±89° 제한을 그대로
 * 쓰며 Roll은 고정된다(up 필드는 건드리지 않는다). 이동은 deltaSeconds에
 * 비례하고, 대각선 이동은 정규화해 축 이동과 같은 속도를 유지한다.
 *
 * 입력 충돌 규칙은 update()가 보장한다. 회전 델타가 있는 프레임에는 팬을
 * 적용하지 않고, 속도 조정 델타가 있는 프레임에는 돌리 이동을 적용하지 않는다.
 * 엔진 라우팅(makeCameraInput)이 이 규칙을 먼저 적용하므로 보통 둘은 겹치지 않는다.
 *
 * @note thread-safe하지 않다. 소유 스레드에서만 부른다.
 * @note Camera를 참조로 잡는다. Camera보다 오래 살 수 없다.
 */
class CameraController final {
public:
    /// @brief 기본 이동 속도이다. 월드 단위/초.
    static constexpr float kDefaultMoveSpeed = 3.0f;

    /// @brief 기본 마우스 회전 감도이다. 라디안/논리 픽셀.
    static constexpr float kDefaultLookSensitivity = 0.003f;

    /// @brief 기본 팬 감도이다. 픽셀당 (eye-target 거리 비율) 단위.
    static constexpr float kDefaultPanSensitivity = 0.002f;

    /// @brief 속도 배율 하한이다.
    static constexpr float kMinSpeedMultiplier = 0.1f;

    /// @brief 속도 배율 상한이다.
    static constexpr float kMaxSpeedMultiplier = 10.0f;

    /// @brief 우클릭 휠 한 노치당 속도 배율 변화율이다.
    static constexpr float kSpeedAdjustmentFactor = 1.25f;

    /// @brief 휠 한 노치가 현재 속도로 얼마를 이동하는지이다. 초 단위 환산이다.
    static constexpr float kWheelMoveSeconds = 0.25f;

    /**
     * @brief 카메라와 감도를 묶는다.
     *
     * @param[in,out] camera          입력을 적용할 카메라.
     * @param[in]     moveSpeed       이동 속도. 월드 단위/초. 음수·비유한 값은 기본값.
     * @param[in]     lookSensitivity 회전 감도. 라디안/픽셀. 음수·비유한 값은 기본값.
     * @param[in]     panSensitivity  팬 감도. 픽셀당 거리 비율. 음수·비유한 값은 기본값.
     */
    explicit CameraController(Camera& camera, float moveSpeed = kDefaultMoveSpeed,
                              float lookSensitivity = kDefaultLookSensitivity,
                              float panSensitivity = kDefaultPanSensitivity) noexcept;

    CameraController(const CameraController&) = delete;
    CameraController& operator=(const CameraController&) = delete;
    CameraController(CameraController&&) = delete;
    CameraController& operator=(CameraController&&) = delete;

    /**
     * @brief 입력을 카메라에 적용한다.
     *
     * 회전은 deltaSeconds와 무관하게 적용하고, 이동·돌리는 deltaSeconds와 각각의
     * 델타에 비례한다. 팬은 픽셀 델타에 비례한다. deltaSeconds가 0 이하이거나
     * 비유한 값이면 WASD·Space/Shift 이동만 건너뛴다(회전·팬·돌리·속도 조정은 적용한다).
     *
     * @param[in] input         이번 프레임 입력.
     * @param[in] deltaSeconds  이전 프레임과의 간격. 초.
     * @return 적용 중 처음 만난 오류. 모두 성공하면 None.
     */
    [[nodiscard]]
    CameraError update(const CameraInput& input, float deltaSeconds) noexcept;

    /// @brief 현재 이동 속도 배율을 반환한다. 우클릭 휠로 바뀐다.
    [[nodiscard]]
    float speedMultiplier() const noexcept;

    /// @brief 속도 배율을 1.0으로 되돌린다 (4-A5 R 키).
    void resetSpeedMultiplier() noexcept;

private:
    Camera& camera_;
    float moveSpeed_;
    float lookSensitivity_;
    float panSensitivity_;
    float speedMultiplier_{1.0f};
};

} // namespace nxt::renderer
