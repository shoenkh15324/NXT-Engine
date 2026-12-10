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
* WASD가 달라지므로, 지금은 이 여섯 개만 고정한다.
 */
enum class Key : std::uint8_t {
    W,
    A,
    S,
    D,
    C,
    Escape,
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
 * @brief 마지막 pollEvents() 이후의 입력 상태이다.
 *
 * 값은 pollEvents()가 갱신한다. 누적량(mouseDelta, wheelDelta)과 이번 프레임에
 * 새로 눌린 키(keyPressed)는 pollEvents()마다 0으로 돌아간다. keyDown은 눌린
 * 동안 프레임을 넘어 유지된다.
 *
 * @note 좌표 단위는 창의 논리 픽셀이다. OS 배율이 달라도 감도가 같게 느껴지도록
 *       백엔드가 buffer 픽셀이 아니라 논리 좌표를 넣는다.
 */
struct InputState {
    std::array<bool, kKeyCount> keyDown{};
    std::array<bool, kKeyCount> keyPressed{};
    float mouseDeltaX{0.0f};
    float mouseDeltaY{0.0f};
    float wheelDelta{0.0f};

    /// @brief 해당 키가 눌려 있는지 반환한다.
    [[nodiscard]]
    constexpr bool down(Key key) const noexcept {
        return keyDown[keyIndex(key)];
    }

    /// @brief 이번 pollEvents()에서 새로 눌렸는지 반환한다.
    [[nodiscard]]
    constexpr bool pressed(Key key) const noexcept {
        return keyPressed[keyIndex(key)];
    }
};

} // namespace nxt::platform::input
