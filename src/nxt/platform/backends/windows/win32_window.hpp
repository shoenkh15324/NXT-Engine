#pragma once

#include <cstdint>
#include <nxt/platform/window/window.hpp>

namespace nxt::platform::win32 {

using nxt::platform::window::NativeWindow;
using nxt::platform::window::Window;

/**
 * @brief HWND로 구현한 창이다.
 *
 * 창 클래스 등록과 HWND 생성은 createWindow()가 수행한다. 이 클래스는 이미
 * 유효한 HWND를 소유한 상태에서 시작하므로 생성자가 실패하지 않는다.
 * 실패는 정적 팩토리 단계에서 nullptr로 표현된다.
 *
 * @note 이 헤더는 nxt_platform의 PRIVATE 파일이다. 모듈 밖에서 포함되지 않는다.
 * @note Thread safety: thread-safe하지 않다. 주 스레드에서만 조작한다.
 * @note HWND를 소유한다. 소멸할 때 DestroyWindow를 호출한다.
 */
class Win32Window final : public Window {
public:
    /**
     * @brief 이미 생성된 HWND를 소유한다.
     *
     * @param[in] hwnd 유효한 HWND. nullptr은 프로그래머 오류다.
     */
    explicit Win32Window(void* hwnd) noexcept;
    ~Win32Window() override;

    /// HWND를 소유하므로 복사와 이동을 모두 금지한다.
    Win32Window(const Win32Window&) = delete;
    Win32Window& operator=(const Win32Window&) = delete;
    Win32Window(Win32Window&&) = delete;
    Win32Window& operator=(Win32Window&&) = delete;

    /// @brief 창 시스템에 넘길 HWND를 반환한다. Win32는 연결 객체가 없다.
    NativeWindow native() const noexcept override;

    /// @brief 드로잉 영역의 가로 픽셀 수를 반환한다. 창 테두리는 포함하지 않는다.
    std::uint32_t width() const noexcept override;

    /// @brief 드로잉 영역의 세로 픽셀 수를 반환한다. 창 테두리는 포함하지 않는다.
    std::uint32_t height() const noexcept override;

    /// @brief 사용자가 창을 닫지 않았는지 여부를 반환한다.
    bool isOpen() const noexcept override;

    /// @brief 이 창의 대기 중인 메시지를 모두 처리한다.
    void pollEvents() override;

    /// @brief 마지막 pollEvents() 이후의 키·마우스 상태를 반환한다.
    [[nodiscard]]
    input::InputState inputState() const noexcept override;

    /// @brief 마우스 커서를 이 창에 캡처하거나 해제한다.
    void setCursorCaptured(bool captured) override;

    /// @brief 커서가 캡처되어 있는지 반환한다.
    [[nodiscard]]
    bool isCursorCaptured() const noexcept override;

private:
    /// @brief 눌린 키와 이번 프레임 엣지를 모두 지운다.
    void clearKeys() noexcept;

    /// @brief 키 하나의 눌림 상태를 갱신하고 처음 눌린 프레임에 엣지를 세운다.
    void setKeyState(input::Key key, bool down) noexcept;

    /// @brief 가상 키 코드를 입력 키로 바꾸어 눌림 상태를 갱신한다.
    void updateKeyState(std::uintptr_t virtualKey, bool down) noexcept;

    /// @brief 눌린 마우스 버튼이 하나라도 있는지 반환한다.
    [[nodiscard]]
    bool anyMouseButtonDown() const noexcept;

    /// @brief 마우스 버튼 상태를 갱신하고 캡처를 걸거나 푼다.
    void setMouseButtonState(input::MouseButton button, bool down);

    /// @brief 메시지 좌표를 DPI 배율로 나눈 논리 픽셀 좌표로 바꾼다.
    void logicalPointOf(std::intptr_t lParam, float& pointX, float& pointY) const noexcept;

    /// @brief 원시 픽셀 좌표를 클라이언트 정규화 좌표로 바꾼다.
    void updateMouseNdc(int rawX, int rawY) noexcept;

    /// @brief 입력 관련 Windows 메시지를 입력 상태에 반영한다.
    void handleInputMessage(std::uint32_t message, std::uintptr_t wParam, std::intptr_t lParam);

    /**
     * @brief 창 핸들이다.
     *
     * windows.h를 헤더에서 제외하기 위해 불투명 포인터로 보관한다.
     * 이 클래스의 private 멤버이고 이 TU 밖에서 읽히지 않으므로 안전하다.
     */
    void* hwnd_{nullptr};

    input::InputState input_{};
    bool captured_{false};

    // 캡처 없이 우클릭/중클릭 드래그 중 델타를 구하기 위한 이전 논리 위치이다.
    float lastDragX_{0.0f};
    float lastDragY_{0.0f};
    bool dragPositionValid_{false};
};

} // namespace nxt::platform::win32
