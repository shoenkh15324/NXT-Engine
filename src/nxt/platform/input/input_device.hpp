#pragma once

// 키보드·마우스 등 입력 디바이스 추상화.
// 지금은 카메라 입력(3-A5)에 필요한 키와 프레임 단위 상태만 둔다. 장치 열거,
// 게임패드, 텍스트 입력은 실제 요구가 생길 때 확장한다.

#include <array>
#include <cstddef>
#include <cstdint>

namespace nxt::platform::input {

/**
 * @brief 카메라 입력이 읽는 키이다.
 *
 * 물리 키 위치를 기준으로 한다. 플랫폼별 키 매핑을 따로 두면 레이아웃에 따라
 * WASD가 달라지므로, 지금은 이 키 집합만 고정한다.
 */
enum class Key : std::uint8_t {
    W,
    A,
    S,
    D,
    Space,
    Shift,
    C,
    Escape,
    Digit1,
    Digit2,
    Digit3,
    Digit4,
    Home,
    R,
    Count, ///< 배열 크기 계산용. 실제 키가 아니다.
};

/// @brief Key를 keyDown/keyPressed 배열의 인덱스로 바꾼다.
[[nodiscard]]
constexpr std::size_t keyIndex(Key key) noexcept {
    return static_cast<std::size_t>(key);
}

/// @brief 실제 키 개수이다 (Key::Count 제외).
inline constexpr std::size_t kKeyCount = static_cast<std::size_t>(Key::Count);

/**
 * @brief 마우스 버튼이다.
 *
 * 백엔드는 플랫폼 버튼 코드를 이 값으로 번역한다. LMB·RMB·MMB만 둔다.
 */
enum class MouseButton : std::uint8_t {
    Left,
    Right,
    Middle,
    Count, ///< 배열 크기 계산용. 실제 버튼이 아니다.
};

/// @brief MouseButton을 mouseButtonDown/mouseButtonPressed 배열의 인덱스로 바꾼다.
[[nodiscard]]
constexpr std::size_t mouseButtonIndex(MouseButton button) noexcept {
    return static_cast<std::size_t>(button);
}

/// @brief 실제 마우스 버튼 개수이다 (MouseButton::Count 제외).
inline constexpr std::size_t kMouseButtonCount = static_cast<std::size_t>(MouseButton::Count);

/**
 * @brief 마지막 pollEvents() 이후의 입력 상태이다.
 *
 * 값은 pollEvents()가 갱신한다. 누적량(mouseDelta, wheelDelta)과 이번 프레임에
 * 새로 눌린 키·버튼(keyPressed, mouseButtonPressed)은 pollEvents()마다 0으로
 * 돌아간다. keyDown은 눌린 동안 프레임을 넘어 유지된다.
 *
 * @note 좌표 단위는 창의 논리 픽셀이다. OS 배율이 달라도 감도가 같게 느껴지도록
 *       백엔드가 buffer 픽셀이 아니라 논리 좌표를 넣는다.
 */
struct InputState {
    std::array<bool, kKeyCount> keyDown{};
    std::array<bool, kKeyCount> keyPressed{};
    std::array<bool, kMouseButtonCount> mouseButtonDown{};    ///< 눌린 동안 유지된다.
    std::array<bool, kMouseButtonCount> mouseButtonPressed{}; ///< 이번 프레임 엣지이다.
    float mouseDeltaX{0.0f};
    float mouseDeltaY{0.0f};
    float wheelDelta{0.0f};

    /**
     * @brief 마지막으로 보고된 마우스 위치를 창 기준 정규화 좌표로 바꾼 좌표이다.
     *
     * x는 오른쪽이 양수, y는 위쪽이 양수이며, 창 중심이 (0, 0), 모서리가 ±1이다.
     * 백엔드가 논리 픽셀 위치를 창 크기로 나눠 채운다. 선택 피킹의 입력이다.
     */
    float mouseNdcX{0.0f};
    float mouseNdcY{0.0f};

    /// @brief 해당 키가 눌려 있는지 반환한다.
    [[nodiscard]]
    constexpr bool down(Key key) const noexcept {
        return keyDown[keyIndex(key)];
    }

    /// @brief 해당 마우스 버튼이 눌려 있는지 반환한다.
    [[nodiscard]]
    constexpr bool down(MouseButton button) const noexcept {
        return mouseButtonDown[mouseButtonIndex(button)];
    }

    /// @brief 이번 pollEvents()에서 새로 눌렸는지 반환한다.
    [[nodiscard]]
    constexpr bool pressed(Key key) const noexcept {
        return keyPressed[keyIndex(key)];
    }

    /// @brief 이번 pollEvents()에서 새로 눌렸는지 반환한다.
    [[nodiscard]]
    constexpr bool pressed(MouseButton button) const noexcept {
        return mouseButtonPressed[mouseButtonIndex(button)];
    }

    /**
     * @brief 마우스 버튼의 눌림 상태를 반영한다. 백엔드만 호출한다.
     *
     * @p down이 true이고 직전에 떨어져 있었을 때만 mouseButtonPressed를 켠다.
     * 떼는 동작은 mouseButtonDown만 내리고 이번 프레임의 엣지는 남긴다.
     */
    constexpr void setMouseButtonDown(MouseButton button, bool down) noexcept {
        const std::size_t index = mouseButtonIndex(button);
        if (down && !mouseButtonDown[index]) {
            mouseButtonDown[index] = true;
            mouseButtonPressed[index] = true;
            return;
        }
        if (!down) {
            mouseButtonDown[index] = false;
        }
    }

    /// @brief 마우스 버튼의 눌림과 엣지를 모두 끈다. 키 상태는 유지한다.
    void clearMouseButtons() noexcept {
        mouseButtonDown.fill(false);
        mouseButtonPressed.fill(false);
    }
};

} // namespace nxt::platform::input
