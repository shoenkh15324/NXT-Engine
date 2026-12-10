#pragma once

#include <cstdint>
#include <memory>
#include <nxt/platform/input/input_device.hpp>
#include <string_view>

namespace nxt::platform::window {

/**
 * @brief 창 시스템에 넘겨야 하는 원시 핸들 묶음이다.
 *
 * 창 식별자 하나만으로는 surface를 만들 수 없는 창 시스템이 있다.
 * Win32는 { hinstance, hwnd }를 요구하지만 hinstance는 GetModuleHandle(nullptr)로
 * 대체할 수 있어 필드를 늘리지 않는다. Wayland는 display 연결 객체까지 요구한다.
 *
 * @note Window가 살아 있는 동안에만 유효하다. 창이 닫히면 dangling이 된다.
 */
struct NativeWindow {
    void* handle{nullptr};  ///< HWND | wl_surface*
    void* display{nullptr}; ///< 연결 객체. Win32는 항상 nullptr, Wayland는 wl_display*.
};

/**
 * @brief 창 생성에 필요한 설정이다.
 *
 * 모든 필드에 기본값이 있으므로 뒤에 필드를 추가해도 기존 호출은 그대로 컴파일된다.
 *
 * @note title은 호출 중 유효하면 충분하다. 백엔드는 생성 시 복사한다.
 */
struct WindowDesc {
    std::uint32_t width{1280};
    std::uint32_t height{720};
    std::string_view title{"NXT"};
};

/**
 * @brief OS가 만든 창을 사용하기 위한 인터페이스다.
 *
 * 구현은 platform/backends/<os>/ 에 있고 createWindow()로만 얻을 수 있다.
 * backend 헤더를 직접 include하지 않는다.
 *
 * @note Thread safety: thread-safe하지 않다. 생성·조작·파괴는 같은 스레드에서
 *       해야 하며 그 스레드는 하나여야 한다. 관례상 주 스레드다.
 */
class Window {
public:
    virtual ~Window() = default;

    /// @brief 창 시스템에 넘길 원시 핸들을 반환한다.
    [[nodiscard]]
    virtual NativeWindow native() const noexcept = 0;

    /// @brief 창이 그려지는 실제 가로 픽셀 수를 반환한다.
    [[nodiscard]]
    virtual std::uint32_t width() const noexcept = 0;

    /// @brief 창이 그려지는 실제 세로 픽셀 수를 반환한다.
    [[nodiscard]]
    virtual std::uint32_t height() const noexcept = 0;

    /// @brief 사용자가 창을 닫지 않았는지 여부를 반환한다.
    [[nodiscard]]
    virtual bool isOpen() const noexcept = 0;

    /**
     * @brief 대기 중인 OS 이벤트를 처리한다.
     *
     * 닫기 요청, 이동, 크기 변화 같은 상태가 반영된다. 프레임마다 한 번 이상
     * 호출한다. 호출하지 않으면 이벤트 큐가 쌓이고 창이 응답하지 않는다.
     */
    virtual void pollEvents() = 0;

    /**
     * @brief 마지막 pollEvents() 이후의 입력 상태를 반환한다.
     *
     * 프레임마다 pollEvents() 뒤에 한 번 읽는다. 반환값은 값이므로 다음
     * pollEvents()가 갱신해도 이전 값은 남는다.
     */
    [[nodiscard]]
    virtual input::InputState inputState() const noexcept = 0;

    /**
     * @brief 마우스 커서를 이 창에 캡처(잠금)할지 정한다.
     *
     * 캡처 중에는 마우스 이동이 창 밖으로 나가도 회전 입력으로 계속 들어온다.
     * 백엔드가 잠금을 지원하지 않으면 포인터가 창 안에 있는 동안만 입력이 들어온다.
     * 키 상태는 캡처와 무관하게 유지된다.
     *
     * @param[in] captured true면 캡처를 요청하고, false면 즉시 해제한다.
     *
     * @note 창이 포커스를 잃으면 백엔드가 스스로 해제할 수 있다.
     */
    virtual void setCursorCaptured(bool captured) = 0;

    /// @brief 현재 커서가 캡처되어 있는지 반환한다.
    [[nodiscard]]
    virtual bool isCursorCaptured() const noexcept = 0;
};

/**
 * @brief 현재 빌드에 포함된 백엔드로 창을 만든다.
 *
 * @param[in] desc 창 생성 설정.
 * @return 생성된 창. 실패하면 nullptr이며 원인은 로그로 남는다.
 *
 * @note 예외를 던지지 않는다.
 */
[[nodiscard]]
std::unique_ptr<Window> createWindow(const WindowDesc& desc);

} // namespace nxt::platform::window
