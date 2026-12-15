#include <cstdint>
#include <memory>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/platform/backends/windows/win32_window.hpp>
#include <nxt/platform/window/window.hpp>
#include <string>
#include <string_view>

// per-monitor DPI는 Windows 10 1703부터 있다. 낮은 값을 선언된 SDK가
// 넘겨주면 SetProcessDpiAwarenessContext가 선언되지 않는다.
#ifndef _WIN32_WINNT
    #define _WIN32_WINNT 0x0A00
#endif

#ifndef NOMINMAX
    #define NOMINMAX
#endif

#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <windowsx.h>

namespace {

using nxt::platform::window::WindowDesc;

/// 창 클래스 이름이다. 프로세스당 한 번만 등록한다.
constexpr wchar_t kWindowClassName[] = L"NXT_Window";

/**
 * @brief UTF-8 문자열을 UTF-16으로 변환한다.
 *
 * 창 제목은 UTF-16을 요구한다. 로캘 코드 페이지를 쓰면 변환이 조용히 깨지므로
 * CP_UTF8을 명시한다.
 */
[[nodiscard]]
std::wstring toWideString(std::string_view text) {
    if (text.empty()) {
        return {};
    }

    const int length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        NXT_LOG_WARN(Platform, Win32, "window title conversion failed, error={}", ::GetLastError());
        return {};
    }

    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

/**
 * @brief 프로세스가 per-monitor DPI를 인식하도록 만든다.
 *
 * window.hpp의 width()/height()가 "OS 스케일링 영향 없음"을 지키려면 필요하다.
 * 이게 없으면 확대된 화면에서 swapchain 크기와 실제 픽셀 수가 어긋난다.
 * 실패해도 창은 뜨지만 흐릿하게 보인다.
 */
void enablePerMonitorDpiAwareness() {
    if (::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) != FALSE) {
        NXT_LOG_DEBUG(Platform, Win32, "per-monitor DPI awareness V2 enabled");
        return;
    }
    NXT_LOG_WARN(Platform, Win32, "per-monitor DPI awareness unavailable, falling back to system aware");
    ::SetProcessDPIAware();
}

/**
 * @brief 창 클래스를 등록한다. 프로세스에서 한 번만 실제로 수행한다.
 *
 * 이미 등록된 경우 ERROR_CLASS_ALREADY_EXISTS는 성공으로 본다.
 */
[[nodiscard]]
bool registerWindowClass() {
    static const bool registered = [] {
        enablePerMonitorDpiAwareness();

        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(WNDCLASSEXW);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = ::DefWindowProcW;
        windowClass.hInstance = ::GetModuleHandleW(nullptr);
        // IDC_ARROW를 그대로 쓸 수 없다. MAKEINTRESOURCE가 LPSTR로 확장되어
        // LoadCursorW의 LPCWSTR 인자에 맞지 않는다.
        windowClass.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        windowClass.lpszClassName = kWindowClassName;

        if (::RegisterClassExW(&windowClass) != 0) {
            NXT_LOG_DEBUG(Platform, Win32, "window class registered");
            return true;
        }

        const DWORD error = ::GetLastError();
        if (error == ERROR_CLASS_ALREADY_EXISTS) {
            return true;
        }

        NXT_LOG_ERROR(Platform, Win32, "RegisterClassExW failed, error={}", error);
        return false;
    }();

    return registered;
}

/// 드로잉 영역의 사각형을 반환한다. 실패하면 빈 사각형이다.
[[nodiscard]]
RECT clientRectOf(HWND hwnd) noexcept {
    RECT rect{};
    ::GetClientRect(hwnd, &rect);
    return rect;
}

/**
 * @brief 설정에 맞는 HWND를 만든다.
 *
 * 리사이즈가 가능해야 swapchain 재생성을 검증할 수 있으므로 WS_OVERLAPPEDWINDOW를 쓴다.
 */
[[nodiscard]]
HWND createNativeWindow(const WindowDesc& desc) {
    if (!registerWindowClass()) {
        return nullptr;
    }

    // 드로잉 영역이 요청한 크기가 되도록 비클라이언트 영역을 더해 준다.
    // DPI에 정확한 조절을 원하면 AdjustWindowRectExForDpi가 필요하지만,
    // 드로잉 영역 크기는 DPI와 무관하므로 swapchain에는 영향이 없다.
    RECT adjusted{0, 0, static_cast<LONG>(desc.width), static_cast<LONG>(desc.height)};
    if (::AdjustWindowRectEx(&adjusted, WS_OVERLAPPEDWINDOW, FALSE, 0) == FALSE) {
        NXT_LOG_ERROR(Platform, Win32, "AdjustWindowRectEx failed, error={}", ::GetLastError());
        return nullptr;
    }

    const std::wstring title = toWideString(desc.title);
    HWND hwnd = ::CreateWindowExW(0, kWindowClassName, title.c_str(), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                  adjusted.right - adjusted.left, adjusted.bottom - adjusted.top, nullptr, nullptr,
                                  ::GetModuleHandleW(nullptr), nullptr);
    if (hwnd == nullptr) {
        NXT_LOG_ERROR(Platform, Win32, "CreateWindowExW failed, error={}", ::GetLastError());
        return nullptr;
    }

    // WS_OVERLAPPEDWINDOW에 WS_VISIBLE이 들어 있지 않다. 스타일로 표시하지 않고
    // 여기서 ShowWindow를 호출하는 이유는, 위치를 잡은 뒤에 보여야 창이
    // 잘못된 위치에서 한 프레임 깜빡이지 않는다.
    ::ShowWindow(hwnd, SW_SHOW);
    return hwnd;
}

} // namespace

namespace nxt::platform::win32 {

using nxt::platform::window::NativeWindow;
using nxt::platform::window::Window;

Win32Window::Win32Window(void* hwnd) noexcept : hwnd_{hwnd} {}

Win32Window::~Win32Window() {
    // 창이 이미 파괴됐어도 숨긴 커서와 캡처는 되돌린다.
    setCursorCaptured(false);

    // 사용자가 X 버튼으로 이미 닫았다면 hwnd_는 오래된 값이다.
    // IsWindow로 확인한 뒤에만 부수적으로 다시 파괴하지 않는다.
    const auto hwnd = static_cast<HWND>(hwnd_);
    if ((hwnd != nullptr) && (::IsWindow(hwnd) != FALSE)) {
        NXT_LOG_DEBUG(Platform, Win32, "window destroyed");
        ::DestroyWindow(hwnd);
    }
}

NativeWindow Win32Window::native() const noexcept {
    // Win32의 VkSurfaceKHR는 hinstance을 함께 요구하지만 GetModuleHandle(nullptr)로
    // 대체할 수 있다. 그래서 연결 객체를 넘길 자리가 없다.
    return NativeWindow{hwnd_, nullptr};
}

std::uint32_t Win32Window::width() const noexcept {
    const RECT rect = clientRectOf(static_cast<HWND>(hwnd_));
    return static_cast<std::uint32_t>(rect.right - rect.left);
}

std::uint32_t Win32Window::height() const noexcept {
    const RECT rect = clientRectOf(static_cast<HWND>(hwnd_));
    return static_cast<std::uint32_t>(rect.bottom - rect.top);
}

bool Win32Window::isOpen() const noexcept {
    // DefWindowProc가 WM_CLOSE를 처리해 DestroyWindow를 호출한다. 그래서 창이
    // 살아 있는지만 보면 닫힘 여부가 된다. 별도 상태 플래그가 필요 없다.
    return ::IsWindow(static_cast<HWND>(hwnd_)) != FALSE;
}

void Win32Window::pollEvents() {
    const auto hwnd = static_cast<HWND>(hwnd_);

    // 누적량과 엣지는 프레임마다 새로 센다. keyDown은 눌린 동안 유지된다.
    input_.mouseDeltaX = 0.0f;
    input_.mouseDeltaY = 0.0f;
    input_.wheelDelta = 0.0f;
    input_.keyPressed.fill(false);
    input_.mouseButtonPressed.fill(false);

    // 포커스를 잃으면 키보드 메시지가 오지 않는다. 눌린 키와 캡처를 함께 푼다.
    if (::GetForegroundWindow() != hwnd) {
        clearKeys();
        setCursorCaptured(false);
    }

    const auto setKey = [this](input::Key key, bool down) {
        const std::size_t index = input::keyIndex(key);
        if (!down) {
            input_.keyDown[index] = false;
            return;
        }
        if (!input_.keyDown[index]) {
            input_.keyDown[index] = true;
            input_.keyPressed[index] = true;
        }
    };

    const auto updateKey = [&setKey](WPARAM virtualKey, bool down) {
        switch (virtualKey) {
            case 'W':
                setKey(input::Key::W, down);
                break;
            case 'A':
                setKey(input::Key::A, down);
                break;
            case 'S':
                setKey(input::Key::S, down);
                break;
            case 'D':
                setKey(input::Key::D, down);
                break;
            case 'C':
                setKey(input::Key::C, down);
                break;
            case VK_ESCAPE:
                setKey(input::Key::Escape, down);
                break;
            case VK_F1:
                setKey(input::Key::F1, down);
                break;
            case VK_F2:
                setKey(input::Key::F2, down);
                break;
            case VK_F3:
                setKey(input::Key::F3, down);
                break;
            case VK_HOME:
                setKey(input::Key::Home, down);
                break;
            case 'R':
                setKey(input::Key::R, down);
                break;
            default:
                break;
        }
    };

    const auto anyMouseButtonDown = [this] {
        for (bool buttonDown : input_.mouseButtonDown) {
            if (buttonDown) {
                return true;
            }
        }
        return false;
    };

    const auto setMouseButton = [this, hwnd, &anyMouseButtonDown](input::MouseButton button, bool down) {
        const bool wasDown = input_.down(button);
        input_.setMouseButtonDown(button, down);
        if (wasDown != down) {
            NXT_LOG_INFO(Platform, Win32, "mouse button {}: {}", down ? "down" : "up", static_cast<int>(button));
        }

        if (down) {
            // 커서 캡처 중이 아닐 때는 창 밖에서 떼어도 WM_*BUTTONUP을 받도록
            // 이 창에 캡처를 건다. 마지막 버튼을 떼면 아래쪽에서 해제한다.
            if (!captured_) {
                ::SetCapture(hwnd);
            }
            return;
        }
        if (!captured_ && !anyMouseButtonDown()) {
            ::ReleaseCapture();
        }
    };

    const auto logicalPointOf = [hwnd](LPARAM lParam, float& pointX, float& pointY) {
        const UINT dpi = ::GetDpiForWindow(hwnd);
        const float scale = (dpi > 0) ? static_cast<float>(dpi) / 96.0f : 1.0f;
        pointX = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        pointY = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
    };

    const auto updateMouseNdc = [this, hwnd](int rawX, int rawY) {
        const RECT client = clientRectOf(hwnd);
        const float width = static_cast<float>(client.right - client.left);
        const float height = static_cast<float>(client.bottom - client.top);
        if ((width <= 0.0f) || (height <= 0.0f)) {
            return;
        }
        input_.mouseNdcX = (2.0f * static_cast<float>(rawX) / width) - 1.0f;
        input_.mouseNdcY = 1.0f - (2.0f * static_cast<float>(rawY) / height);
    };

    const auto handleInput = [this, hwnd, &updateKey, &setMouseButton, &updateMouseNdc,
                              &logicalPointOf](const MSG& message) {
        switch (message.message) {
            case WM_KEYDOWN:
                updateKey(message.wParam, true);
                break;
            case WM_KEYUP:
                updateKey(message.wParam, false);
                break;
            case WM_MOUSEMOVE: {
                const int rawX = GET_X_LPARAM(message.lParam);
                const int rawY = GET_Y_LPARAM(message.lParam);
                updateMouseNdc(rawX, rawY);

                if (captured_) {
                    const RECT client = clientRectOf(hwnd);
                    const int centerX = (client.right - client.left) / 2;
                    const int centerY = (client.bottom - client.top) / 2;

                    // DPI 배율을 나눠 논리 픽셀 감도로 맞춘다. Wayland의 표면 좌표도
                    // 논리 좌표이므로 두 플랫폼의 감도가 같아진다.
                    const UINT dpi = ::GetDpiForWindow(hwnd);
                    const float scale = (dpi > 0) ? static_cast<float>(dpi) / 96.0f : 1.0f;
                    input_.mouseDeltaX += static_cast<float>(rawX - centerX) / scale;
                    input_.mouseDeltaY += static_cast<float>(rawY - centerY) / scale;

                    if ((rawX != centerX) || (rawY != centerY)) {
                        POINT target{centerX, centerY};
                        ::ClientToScreen(hwnd, &target);
                        ::SetCursorPos(target.x, target.y);
                    }
                    break;
                }

                // 캡처가 아니면 우클릭/중클릭 드래그 동안만 델타를 쌓는다.
                if (input_.down(input::MouseButton::Right) || input_.down(input::MouseButton::Middle)) {
                    float pointX = 0.0f;
                    float pointY = 0.0f;
                    logicalPointOf(message.lParam, pointX, pointY);
                    if (dragPositionValid_) {
                        input_.mouseDeltaX += pointX - lastDragX_;
                        input_.mouseDeltaY += pointY - lastDragY_;
                    }
                    lastDragX_ = pointX;
                    lastDragY_ = pointY;
                    dragPositionValid_ = true;
                }
                break;
            }
            case WM_MOUSEWHEEL:
                input_.wheelDelta += static_cast<float>(GET_WHEEL_DELTA_WPARAM(message.wParam)) / 120.0f;
                break;
            case WM_LBUTTONDOWN:
                updateMouseNdc(GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam));
                setMouseButton(input::MouseButton::Left, true);
                break;
            case WM_LBUTTONUP:
                setMouseButton(input::MouseButton::Left, false);
                break;
            case WM_RBUTTONDOWN: {
                updateMouseNdc(GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam));
                float pointX = 0.0f;
                float pointY = 0.0f;
                logicalPointOf(message.lParam, pointX, pointY);
                lastDragX_ = pointX;
                lastDragY_ = pointY;
                dragPositionValid_ = true;
                setMouseButton(input::MouseButton::Right, true);
                break;
            }
            case WM_RBUTTONUP:
                setMouseButton(input::MouseButton::Right, false);
                if (!input_.down(input::MouseButton::Right) && !input_.down(input::MouseButton::Middle)) {
                    dragPositionValid_ = false;
                }
                break;
            case WM_MBUTTONDOWN: {
                updateMouseNdc(GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam));
                float pointX = 0.0f;
                float pointY = 0.0f;
                logicalPointOf(message.lParam, pointX, pointY);
                lastDragX_ = pointX;
                lastDragY_ = pointY;
                dragPositionValid_ = true;
                setMouseButton(input::MouseButton::Middle, true);
                break;
            }
            case WM_MBUTTONUP:
                setMouseButton(input::MouseButton::Middle, false);
                if (!input_.down(input::MouseButton::Right) && !input_.down(input::MouseButton::Middle)) {
                    dragPositionValid_ = false;
                }
                break;
            case WM_CAPTURECHANGED:
                // OS가 캡처를 거둬 버튼 놓기 메시지가 오지 않을 수 있다.
                input_.clearMouseButtons();
                dragPositionValid_ = false;
                break;
            default:
                break;
        }
    };

    MSG message{};
    int processed = 0;
    while (::PeekMessageW(&message, hwnd, 0, 0, PM_REMOVE) != FALSE) {
        handleInput(message);
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
        ++processed;
    }

    if (processed > 0) {
        NXT_LOG_TRACE(Platform, Win32, "processed {} message(s)", processed);
    }
}

input::InputState Win32Window::inputState() const noexcept {
    return input_;
}

bool Win32Window::isCursorCaptured() const noexcept {
    return captured_;
}

void Win32Window::setCursorCaptured(bool captured) {
    // 해제 요청 자체가 버튼 해제 경로다. 이미 해제 상태여도 무해하다.
    if (!captured) {
        input_.clearMouseButtons();
    }
    if (captured == captured_) {
        return;
    }

    const auto hwnd = static_cast<HWND>(hwnd_);
    const bool windowValid = (hwnd != nullptr) && (::IsWindow(hwnd) != FALSE);

    if (captured) {
        if (!windowValid) {
            return;
        }

        // 커서를 클라이언트 중앙으로 옮긴 뒤 캡처한다. 이후 WM_MOUSEMOVE는
        // 중앙에서 벗어난 거리로 회전량을 계산하고 다시 중앙으로 되돌린다.
        RECT client = clientRectOf(hwnd);
        POINT center{(client.right - client.left) / 2, (client.bottom - client.top) / 2};
        ::ClientToScreen(hwnd, &center);
        ::SetCursorPos(center.x, center.y);
        ::SetCapture(hwnd);

        // ShowCursor는 표시 횟수를 센다. 음수가 될 때까지 호출해야 확실히 숨는다.
        while (::ShowCursor(FALSE) >= 0) {
        }

        captured_ = true;
        input_.mouseDeltaX = 0.0f;
        input_.mouseDeltaY = 0.0f;
        NXT_LOG_INFO(Platform, Win32, "pointer captured (C toggles, Esc releases)");
        return;
    }

    ::ReleaseCapture();
    // 엔진이 숨긴 커서를 되돌린다. 표시 횟수가 0 이상이 될 때까지만 되돌린다.
    while (::ShowCursor(TRUE) < 0) {
    }
    captured_ = false;
    input_.mouseDeltaX = 0.0f;
    input_.mouseDeltaY = 0.0f;
    NXT_LOG_INFO(Platform, Win32, "pointer released");
}

void Win32Window::clearKeys() noexcept {
    input_.keyDown.fill(false);
    input_.keyPressed.fill(false);
    input_.clearMouseButtons();
    dragPositionValid_ = false;
}

} // namespace nxt::platform::win32

std::unique_ptr<nxt::platform::window::Window>
nxt::platform::window::createWindow(const nxt::platform::window::WindowDesc& desc) {
    HWND hwnd = createNativeWindow(desc);
    if (hwnd == nullptr) {
        return nullptr;
    }
    return std::make_unique<nxt::platform::win32::Win32Window>(hwnd);
}
