#include "pointer-constraints-client-protocol.h"
#include "relative-pointer-client-protocol.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <libdecor.h>
#include <memory>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/platform/backends/linux/wayland_window.hpp>
#include <nxt/platform/window/window.hpp>
#include <poll.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <wayland-client.h>

// wayland-scanner가 빌드 디렉터리에 생성한다 (platform/CMakeLists.txt).
// 소스가 아니라 생성물이므로 저장소에 커밋하지 않는다. libdecor를 쓸 수 없는
// 환경에서만 xdg-shell을 직접 쓴다.
#include "xdg-shell-client-protocol.h"

#include <nxt/platform/backends/linux/wayland_callbacks.hpp>

namespace nxt::platform::wayland {

namespace {

/// @brief wl_keyboard.key의 xkb 키코드에서 evdev 키코드를 빼는 값이다.
constexpr std::uint32_t kXkbKeycodeOffset = 8;

// 아래 evdev 코드들은 서로 8 차이가 나는 쌍이 없어야 한다. xkb 규약(evdev + 8)과
// raw evdev 규약을 같은 표에서 해석하므로, 8 차이 쌍이 있으면 한 규약의 코드가
// 다른 키로 잘못 매핑된다. 기능 키(F1~F4 등)는 이 조건을 깨기 쉽고(RightShift 54가
// F4 62와, C 46이 RightShift 54와 겹친다) 일부 노트북·데스크톱에서 OS가 선점하므로
// 기능 단축키는 숫자 1~4(evdev 2~5)를 쓴다. RightShift도 매핑하지 않는다.

/// @brief WASD·상하 이동·C·Esc·단축키의 evdev 키코드이다.
constexpr std::uint32_t kEvdevKeyEscape = 1;
constexpr std::uint32_t kEvdevKey1 = 2;
constexpr std::uint32_t kEvdevKey2 = 3;
constexpr std::uint32_t kEvdevKey3 = 4;
constexpr std::uint32_t kEvdevKey4 = 5;
constexpr std::uint32_t kEvdevKeyW = 17;
constexpr std::uint32_t kEvdevKeyA = 30;
constexpr std::uint32_t kEvdevKeyS = 31;
constexpr std::uint32_t kEvdevKeyD = 32;
constexpr std::uint32_t kEvdevKeyLeftShift = 42;
constexpr std::uint32_t kEvdevKeySpace = 57;
constexpr std::uint32_t kEvdevKeyC = 46;
constexpr std::uint32_t kEvdevKeyR = 19;
constexpr std::uint32_t kEvdevKeyHome = 102;

/// @brief wl_pointer.button의 Linux 입력 코드(BTN_LEFT/RIGHT/MIDDLE)이다.
constexpr std::uint32_t kBtnLeft = 272;
constexpr std::uint32_t kBtnRight = 273;
constexpr std::uint32_t kBtnMiddle = 274;

} // namespace

input::InputState WaylandWindow::inputState() const noexcept {
    return input_;
}

bool WaylandWindow::isCursorCaptured() const noexcept {
    return captured_;
}

void WaylandWindow::setCursorCaptured(bool captured) {
    // 해제 요청 자체가 버튼 해제 경로다. 이미 해제 상태여도 무해하다.
    if (!captured) {
        input_.clearMouseButtons();
    }

    if (captured == captured_) {
        return;
    }

    if (!captured) {
        releasePointerLock();
        input_.mouseDeltaX = 0.0f;
        input_.mouseDeltaY = 0.0f;
        return;
    }

    if ((surface_ == nullptr) || (pointer_ == nullptr)) {
        NXT_LOG_WARN(Platform, Window, "pointer capture unavailable: no pointer");
        return;
    }

    // 상대 포인터가 없으면 잠금만 해서는 회전 입력을 받을 수 없다. 잠그지 않고
    // 포인터가 창 안에 있는 동안의 상대 이동을 쓴다.
    if ((pointerConstraints_ == nullptr) || (relativePointer_ == nullptr)) {
        captured_ = true;
        input_.mouseDeltaX = 0.0f;
        input_.mouseDeltaY = 0.0f;
        NXT_LOG_WARN(Platform, Window, "wayland pointer lock unavailable; mouse look follows the pointer");
        return;
    }

    lockedPointer_ = zwp_pointer_constraints_v1_lock_pointer(pointerConstraints_, surface_, pointer_, nullptr,
                                                             ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
    if (lockedPointer_ == nullptr) {
        captured_ = true;
        input_.mouseDeltaX = 0.0f;
        input_.mouseDeltaY = 0.0f;
        NXT_LOG_WARN(Platform, Window, "wayland pointer lock request failed; mouse look follows the pointer");
        return;
    }

    zwp_locked_pointer_v1_add_listener(lockedPointer_, &kLockedPointerListener, this);
    captured_ = true;
    input_.mouseDeltaX = 0.0f;
    input_.mouseDeltaY = 0.0f;
    NXT_LOG_INFO(Platform, Window, "pointer captured (C toggles, Esc releases)");
}

void WaylandWindow::applyKeyState(std::uint32_t rawKey, bool down) noexcept {
    // wl_keyboard.key는 보통 xkb 키코드(evdev + 8)지만, 일부 컴포지터/환경은
    // raw evdev를 그대로 보낸다. 두 규약을 모두 시도해 환경 차이를 흡수한다.
    // 이 표의 evdev 코드들은 서로 8 차이가 없도록 유지한다(위 주석 참조). 그래야
    // 한 규약의 코드가 다른 규약의 키로 오인되지 않는다.
    const auto mapCode = [](std::uint32_t code, input::Key& out, const char*& name) noexcept {
        switch (code) {
            case kEvdevKeyW:
                out = input::Key::W;
                name = "W";
                return true;
            case kEvdevKeyA:
                out = input::Key::A;
                name = "A";
                return true;
            case kEvdevKeyS:
                out = input::Key::S;
                name = "S";
                return true;
            case kEvdevKeyD:
                out = input::Key::D;
                name = "D";
                return true;
            case kEvdevKeySpace:
                out = input::Key::Space;
                name = "Space";
                return true;
            case kEvdevKeyLeftShift:
                out = input::Key::Shift;
                name = "LeftShift";
                return true;
            case kEvdevKeyC:
                out = input::Key::C;
                name = "C";
                return true;
            case kEvdevKeyEscape:
                out = input::Key::Escape;
                name = "Escape";
                return true;
            case kEvdevKey1:
                out = input::Key::Digit1;
                name = "1";
                return true;
            case kEvdevKey2:
                out = input::Key::Digit2;
                name = "2";
                return true;
            case kEvdevKey3:
                out = input::Key::Digit3;
                name = "3";
                return true;
            case kEvdevKey4:
                out = input::Key::Digit4;
                name = "4";
                return true;
            case kEvdevKeyHome:
                out = input::Key::Home;
                name = "Home";
                return true;
            case kEvdevKeyR:
                out = input::Key::R;
                name = "R";
                return true;
            default:
                return false;
        }
    };

    input::Key key{};
    const char* keyName = nullptr;
    bool mapped = false;
    if (rawKey >= kXkbKeycodeOffset) {
        mapped = mapCode(rawKey - kXkbKeycodeOffset, key, keyName);
    }
    if (!mapped) {
        mapped = mapCode(rawKey, key, keyName);
    }

    if (!mapped) {
        // 매핑하지 않은 키는 누를 때만, 원본 코드를 함께 남긴다. 반복 입력으로
        // 로그가 넘치지 않게 release는 버린다.
        if (down) {
            NXT_LOG_DEBUG(Platform, Window, "wayland key unmapped: key={} (evdev={})", rawKey,
                          (rawKey >= kXkbKeycodeOffset) ? (rawKey - kXkbKeycodeOffset) : rawKey);
        }
        return;
    }

    const std::size_t index = input::keyIndex(key);
    if (down) {
        if (!input_.keyDown[index]) {
            input_.keyDown[index] = true;
            input_.keyPressed[index] = true;
            NXT_LOG_INFO(Platform, Window, "key down: {} (key={})", keyName, rawKey);
        }
        return;
    }
    if (input_.keyDown[index]) {
        input_.keyDown[index] = false;
        NXT_LOG_INFO(Platform, Window, "key up: {} (key={})", keyName, rawKey);
    }
}

void WaylandWindow::clearKeys() noexcept {
    input_.keyDown.fill(false);
    input_.keyPressed.fill(false);
    input_.clearMouseButtons();
}

void WaylandWindow::releasePointerLock() noexcept {
    if (lockedPointer_ != nullptr) {
        zwp_locked_pointer_v1_destroy(lockedPointer_);
        lockedPointer_ = nullptr;
    }
    if (captured_) {
        captured_ = false;
        NXT_LOG_INFO(Platform, Window, "pointer released");
    }
}

void WaylandCallbacks::seatCapabilities(void* data, wl_seat* seat, std::uint32_t capabilities) {
    auto* self = static_cast<WaylandWindow*>(data);
    const bool hasKeyboard = (capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0;
    const bool hasPointer = (capabilities & WL_SEAT_CAPABILITY_POINTER) != 0;

    if (hasKeyboard && (self->keyboard_ == nullptr)) {
        self->keyboard_ = wl_seat_get_keyboard(seat);
        if (self->keyboard_ != nullptr) {
            wl_keyboard_add_listener(self->keyboard_, &kKeyboardListener, self);
        }
    } else if (!hasKeyboard && (self->keyboard_ != nullptr)) {
        wl_keyboard_destroy(self->keyboard_);
        self->keyboard_ = nullptr;
        self->clearKeys();
    }

    if (hasPointer && (self->pointer_ == nullptr)) {
        self->pointer_ = wl_seat_get_pointer(seat);
        if (self->pointer_ != nullptr) {
            wl_pointer_add_listener(self->pointer_, &kPointerListener, self);
            if (self->relativePointerManager_ != nullptr) {
                self->relativePointer_ =
                    zwp_relative_pointer_manager_v1_get_relative_pointer(self->relativePointerManager_, self->pointer_);
                if (self->relativePointer_ != nullptr) {
                    zwp_relative_pointer_v1_add_listener(self->relativePointer_, &kRelativePointerListener, self);
                }
            }
        }
    } else if (!hasPointer && (self->pointer_ != nullptr)) {
        self->releasePointerLock();
        self->input_.mouseDeltaX = 0.0f;
        self->input_.mouseDeltaY = 0.0f;
        self->input_.clearMouseButtons();
        if (self->relativePointer_ != nullptr) {
            zwp_relative_pointer_v1_destroy(self->relativePointer_);
            self->relativePointer_ = nullptr;
        }
        wl_pointer_destroy(self->pointer_);
        self->pointer_ = nullptr;
    }

    NXT_LOG_INFO(Platform, Window, "seat capabilities: keyboard={} pointer={} (keyboard={} pointer={})", hasKeyboard,
                 hasPointer, (self->keyboard_ != nullptr), (self->pointer_ != nullptr));
}

void WaylandCallbacks::seatName(void*, wl_seat*, const char*) {}

void WaylandCallbacks::keyboardKeymap(void*, wl_keyboard*, std::uint32_t, std::int32_t fd, std::uint32_t) {
    // 키맵을 쓰지 않는다. fd를 닫지 않으면 누수가 난다.
    if (fd >= 0) {
        ::close(fd);
    }
}

void WaylandCallbacks::keyboardEnter(void* data, wl_keyboard*, std::uint32_t, wl_surface*, wl_array*) {
    // 포커스를 얻을 때 눌린 키를 모두 놓은 상태로 시작한다.
    static_cast<WaylandWindow*>(data)->clearKeys();
    NXT_LOG_INFO(Platform, Window, "keyboard focus entered");
}

void WaylandCallbacks::keyboardLeave(void* data, wl_keyboard*, std::uint32_t, wl_surface*) {
    auto* self = static_cast<WaylandWindow*>(data);
    self->clearKeys();
    self->setCursorCaptured(false);
    NXT_LOG_INFO(Platform, Window, "keyboard focus left");
}

void WaylandCallbacks::keyboardKey(void* data, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t key,
                                   std::uint32_t state) {
    // 원본 키 코드를 그대로 넘긴다. applyKeyState가 xkb(evdev+8)와 raw evdev를
    // 모두 시도하므로 컴포지터별 오프셋 차이를 흡수한다.
    auto* self = static_cast<WaylandWindow*>(data);
    NXT_LOG_DEBUG(Platform, Window, "wayland raw key: key={} state={}", key, state);
    self->applyKeyState(key, state == WL_KEYBOARD_KEY_STATE_PRESSED);
}

void WaylandCallbacks::keyboardModifiers(void*, wl_keyboard*, std::uint32_t, std::uint32_t, std::uint32_t,
                                         std::uint32_t, std::uint32_t) {}

void WaylandCallbacks::pointerEnter(void* data, wl_pointer*, std::uint32_t, wl_surface*, wl_fixed_t surfaceX,
                                    wl_fixed_t surfaceY) {
    auto* self = static_cast<WaylandWindow*>(data);
    self->pointerInside_ = true;
    self->lastPointerX_ = static_cast<float>(wl_fixed_to_double(surfaceX));
    self->lastPointerY_ = static_cast<float>(wl_fixed_to_double(surfaceY));
    if ((self->logicalWidth_ > 0) && (self->logicalHeight_ > 0)) {
        self->input_.mouseNdcX = (2.0f * self->lastPointerX_ / static_cast<float>(self->logicalWidth_)) - 1.0f;
        self->input_.mouseNdcY = 1.0f - (2.0f * self->lastPointerY_ / static_cast<float>(self->logicalHeight_));
    }
    NXT_LOG_INFO(Platform, Window, "pointer entered surface");
}

void WaylandCallbacks::pointerLeave(void* data, wl_pointer*, std::uint32_t, wl_surface*) {
    auto* self = static_cast<WaylandWindow*>(data);
    self->pointerInside_ = false;
    // 창 밖으로 나갔으므로 눌린 버튼을 남기지 않는다. 누른 채 나갔다 돌아오면
    // 다시 눌러야 한다.
    self->input_.clearMouseButtons();
    NXT_LOG_INFO(Platform, Window, "pointer left surface");
}

void WaylandCallbacks::pointerMotion(void* data, wl_pointer*, std::uint32_t, wl_fixed_t surfaceX, wl_fixed_t surfaceY) {
    auto* self = static_cast<WaylandWindow*>(data);
    const float x = static_cast<float>(wl_fixed_to_double(surfaceX));
    const float y = static_cast<float>(wl_fixed_to_double(surfaceY));

    if ((self->logicalWidth_ > 0) && (self->logicalHeight_ > 0)) {
        self->input_.mouseNdcX = (2.0f * x / static_cast<float>(self->logicalWidth_)) - 1.0f;
        self->input_.mouseNdcY = 1.0f - (2.0f * y / static_cast<float>(self->logicalHeight_));
    }

    // 캡처 중이고 relative pointer가 있으면 그쪽이 회전을 채운다. 그 외에는
    // 캡처 상태이거나 우클릭/중클릭 드래그 중일 때만 절대 이동 차이를 델타로 쓴다.
    // 캡처를 해제해도 relativePointer_ 객체는 남아 있으므로 captured_까지 함께 봐야 한다.
    const bool relativeActive = self->captured_ && (self->relativePointer_ != nullptr);
    const bool dragActive =
        self->input_.down(input::MouseButton::Right) || self->input_.down(input::MouseButton::Middle);
    if ((!relativeActive) && self->pointerInside_ && (self->captured_ || dragActive)) {
        self->input_.mouseDeltaX += x - self->lastPointerX_;
        self->input_.mouseDeltaY += y - self->lastPointerY_;
    }
    self->lastPointerX_ = x;
    self->lastPointerY_ = y;
}

void WaylandCallbacks::pointerButton(void* data, wl_pointer*, std::uint32_t, std::uint32_t, std::uint32_t button,
                                     std::uint32_t state) {
    auto* self = static_cast<WaylandWindow*>(data);

    input::MouseButton mouseButton{};
    switch (button) {
        case kBtnLeft:
            mouseButton = input::MouseButton::Left;
            break;
        case kBtnRight:
            mouseButton = input::MouseButton::Right;
            break;
        case kBtnMiddle:
            mouseButton = input::MouseButton::Middle;
            break;
        default:
            return;
    }

    const bool downNow = (state == WL_POINTER_BUTTON_STATE_PRESSED);
    const bool wasDown = self->input_.down(mouseButton);
    self->input_.setMouseButtonDown(mouseButton, downNow);
    if (wasDown != downNow) {
        NXT_LOG_INFO(Platform, Window, "mouse button {}: button={}", downNow ? "down" : "up", button);
    }
}

void WaylandCallbacks::pointerAxis(void* data, wl_pointer*, std::uint32_t, std::uint32_t axis, wl_fixed_t value) {
    if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
        return;
    }
    // Wayland의 세로 축은 아래로 갈수록 양수다. Windows의 WM_MOUSEWHEEL은 위로
    // 굴릴 때 양수이므로 부호를 맞춘다. 10은 한 휠 노치의 관례적 크기다.
    auto* self = static_cast<WaylandWindow*>(data);
    const float wheel = -static_cast<float>(wl_fixed_to_double(value)) / 10.0f;
    self->input_.wheelDelta += wheel;
}

void WaylandCallbacks::relativePointerMotion(void* data, zwp_relative_pointer_v1*, std::uint32_t, std::uint32_t,
                                             wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t, wl_fixed_t) {
    auto* self = static_cast<WaylandWindow*>(data);
    if (!self->captured_) {
        return;
    }
    self->input_.mouseDeltaX += static_cast<float>(wl_fixed_to_double(dx));
    self->input_.mouseDeltaY += static_cast<float>(wl_fixed_to_double(dy));
}

void WaylandCallbacks::lockedPointerLocked(void*, zwp_locked_pointer_v1*) {}

void WaylandCallbacks::lockedPointerUnlocked(void* data, zwp_locked_pointer_v1*) {
    // 합성기가 포커스 이동 등으로 잠금을 풀었다. 객체를 정리하고 캡처 상태를
    // 되돌린다. 같은 객체의 콜백 안에서 destroy해도 된다.
    static_cast<WaylandWindow*>(data)->releasePointerLock();
}

// ---- libdecor ----

} // namespace nxt::platform::wayland
