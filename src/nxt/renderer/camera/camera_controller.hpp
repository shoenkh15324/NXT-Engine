#pragma once

#include <cmath>
#include <nxt/renderer/camera/camera.hpp>

namespace nxt::renderer {

/**
 * @brief 한 프레임의 카메라 입력이다.
 *
 * platform 타입을 모르는 값 구조체다. Engine이 Window의 입력 상태를 이 값으로
 * 번역해 CameraController에 넘긴다.
 */
struct CameraInput {
    bool forward{false};    ///< W
    bool backward{false};   ///< S
    bool left{false};       ///< A
    bool right{false};      ///< D
    float lookDeltaX{0.0f}; ///< 마우스 가로 이동. 논리 픽셀. 오른쪽이 양수.
    float lookDeltaY{0.0f}; ///< 마우스 세로 이동. 논리 픽셀. 아래가 양수.
    float zoomDelta{0.0f};  ///< 휠 노치. 위로 굴리면 양수.
};

/**
 * @brief 키보드·마우스 입력을 Camera::move/rotate/zoom으로 옮긴다 (3-A5).
 *
 * update()를 프레임마다 한 번 부른다. 이동은 시선의 수평 성분과 그 오른쪽 축을
 * 쓰고, 회전은 마우스 이동량에 감도를 곱한다. 휠은 FOV를 바꾼다.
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

    /// @brief 기본 휠 줌 감도이다. 라디안/휠 노치.
    static constexpr float kDefaultZoomSensitivity = 0.1f;

    /**
     * @brief 카메라와 감도를 묶는다.
     *
     * @param[in,out] camera          입력을 적용할 카메라.
     * @param[in]     moveSpeed       이동 속도. 월드 단위/초. 음수·비유한 값은 기본값.
     * @param[in]     lookSensitivity 회전 감도. 라디안/픽셀. 음수·비유한 값은 기본값.
     * @param[in]     zoomSensitivity 줌 감도. 라디안/노치. 음수·비유한 값은 기본값.
     */
    explicit CameraController(Camera& camera, float moveSpeed = kDefaultMoveSpeed,
                              float lookSensitivity = kDefaultLookSensitivity,
                              float zoomSensitivity = kDefaultZoomSensitivity) noexcept;

    CameraController(const CameraController&) = delete;
    CameraController& operator=(const CameraController&) = delete;
    CameraController(CameraController&&) = delete;
    CameraController& operator=(CameraController&&) = delete;

    /**
     * @brief 입력을 카메라에 적용한다.
     *
     * 회전과 줌은 deltaSeconds와 무관하게 적용하고, 이동만 deltaSeconds에
     * 비례한다. deltaSeconds가 0 이하이거나 비유한 값이면 이동만 건너뛴다.
     *
     * @param[in] input         이번 프레임 입력.
     * @param[in] deltaSeconds  이전 프레임과의 간격. 초.
     * @return 적용 중 처음 만난 오류. 모두 성공하면 None.
     */
    [[nodiscard]]
    CameraError update(const CameraInput& input, float deltaSeconds) noexcept;

private:
    Camera& camera_;
    float moveSpeed_;
    float lookSensitivity_;
    float zoomSensitivity_;
};

} // namespace nxt::renderer
