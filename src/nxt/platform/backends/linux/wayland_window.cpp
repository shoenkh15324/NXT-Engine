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

using nxt::platform::window::NativeWindow;
using nxt::platform::window::WindowDesc;

namespace {

/// @brief desc 크기가 0일 때 쓰는 논리 크기이다.
constexpr std::uint32_t kFallbackWidth = 1280;
constexpr std::uint32_t kFallbackHeight = 720;

/// @brief 첫 configure를 기다릴 때 허용하는 roundtrip 횟수이다.
constexpr int kInitialConfigureRoundtrips = 3;

/// @brief libdecor 첫 configure를 기다리는 최대 시간이다.
constexpr auto kDecorConfigureTimeout = std::chrono::seconds(2);

/// @brief libdecor_dispatch 한 번에 기다리는 시간이다. 이벤트가 없으면 곧 돌아온다.
constexpr int kDecorDispatchSliceMs = 50;

} // namespace

const wl_registry_listener kRegistryListener = {
    .global = &WaylandCallbacks::global,
    .global_remove = &WaylandCallbacks::globalRemove,
};

const xdg_wm_base_listener kWmBaseListener = {
    .ping = &WaylandCallbacks::ping,
};

const xdg_surface_listener kXdgSurfaceListener = {
    .configure = &WaylandCallbacks::xdgSurfaceConfigure,
};

// Wayland 헤더 버전에 따라 리스너 구조체 뒤에 필드가 더 붙는다. 일부만 지정
// 초기화하면 -Wmissing-field-initializers가 뜨므로 0으로 초기화한 뒤 채운다.
const xdg_toplevel_listener kToplevelListener = [] {
    xdg_toplevel_listener listener{};
    listener.configure = &WaylandCallbacks::toplevelConfigure;
    listener.close = &WaylandCallbacks::toplevelClose;
    return listener;
}();

const wl_surface_listener kSurfaceListener = [] {
    wl_surface_listener listener{};
    listener.enter = &WaylandCallbacks::surfaceEnter;
    listener.leave = &WaylandCallbacks::surfaceLeave;
    return listener;
}();

const wl_output_listener kOutputListener = [] {
    wl_output_listener listener{};
    listener.geometry = &WaylandCallbacks::outputGeometry;
    listener.mode = &WaylandCallbacks::outputMode;
    listener.done = &WaylandCallbacks::outputDone;
    listener.scale = &WaylandCallbacks::outputScale;
    return listener;
}();

// libdecor 인터페이스도 reserved 필드가 있어 0으로 초기화한 뒤 채운다.
// libdecor API가 const 포인터를 받지 않으므로 상수로 두지 않는다.
libdecor_interface kDecorInterface = [] {
    libdecor_interface iface{};
    iface.error = &WaylandCallbacks::decorError;
    return iface;
}();

libdecor_frame_interface kFrameInterface = [] {
    libdecor_frame_interface iface{};
    iface.configure = &WaylandCallbacks::frameConfigure;
    iface.close = &WaylandCallbacks::frameClose;
    iface.commit = &WaylandCallbacks::frameCommit;
    return iface;
}();

const wl_seat_listener kSeatListener = [] {
    wl_seat_listener listener{};
    listener.capabilities = &WaylandCallbacks::seatCapabilities;
    listener.name = &WaylandCallbacks::seatName;
    return listener;
}();

const wl_keyboard_listener kKeyboardListener = [] {
    wl_keyboard_listener listener{};
    listener.keymap = &WaylandCallbacks::keyboardKeymap;
    listener.enter = &WaylandCallbacks::keyboardEnter;
    listener.leave = &WaylandCallbacks::keyboardLeave;
    listener.key = &WaylandCallbacks::keyboardKey;
    listener.modifiers = &WaylandCallbacks::keyboardModifiers;
    return listener;
}();

const wl_pointer_listener kPointerListener = [] {
    wl_pointer_listener listener{};
    listener.enter = &WaylandCallbacks::pointerEnter;
    listener.leave = &WaylandCallbacks::pointerLeave;
    listener.motion = &WaylandCallbacks::pointerMotion;
    listener.button = &WaylandCallbacks::pointerButton;
    listener.axis = &WaylandCallbacks::pointerAxis;
    return listener;
}();

const zwp_relative_pointer_v1_listener kRelativePointerListener = [] {
    zwp_relative_pointer_v1_listener listener{};
    listener.relative_motion = &WaylandCallbacks::relativePointerMotion;
    return listener;
}();

const zwp_locked_pointer_v1_listener kLockedPointerListener = [] {
    zwp_locked_pointer_v1_listener listener{};
    listener.locked = &WaylandCallbacks::lockedPointerLocked;
    listener.unlocked = &WaylandCallbacks::lockedPointerUnlocked;
    return listener;
}();

std::unique_ptr<WaylandWindow> WaylandWindow::create(const WindowDesc& desc) {
    // make_unique는 private 생성자를 부를 수 없다. 여기서만 new를 쓴다.
    auto window = std::unique_ptr<WaylandWindow>(new WaylandWindow());
    if (!window->initialize(desc)) {
        return nullptr;
    }
    return window;
}

WaylandWindow::~WaylandWindow() {
    destroyWaylandObjects();
}

bool WaylandWindow::initialize(const WindowDesc& desc) {
    logicalWidth_ = (desc.width > 0) ? desc.width : kFallbackWidth;
    logicalHeight_ = (desc.height > 0) ? desc.height : kFallbackHeight;
    title_ = std::string(desc.title);

    display_ = wl_display_connect(nullptr);
    if (display_ == nullptr) {
        const char* waylandDisplay = std::getenv("WAYLAND_DISPLAY");
        NXT_LOG_ERROR(Platform, Window, "wl_display_connect failed (WAYLAND_DISPLAY={})",
                      (waylandDisplay != nullptr) ? waylandDisplay : "(unset)");
        // Wayland이 유일한 창 백엔드다. 다른 창 시스템으로 대체하지 않고 이유만 남긴다.
        NXT_LOG_ERROR(Platform, Window, "is a Wayland compositor running? check WAYLAND_DISPLAY and XDG_RUNTIME_DIR");
        return false;
    }

    registry_ = wl_display_get_registry(display_);
    if (registry_ == nullptr) {
        NXT_LOG_ERROR(Platform, Window, "wl_display_get_registry failed");
        return false;
    }
    wl_registry_add_listener(registry_, &kRegistryListener, this);

    // 첫 roundtrip에서 compositor와 xdg_wm_base를 바인딩한다. compositor가 없으면
    // 표면을 만들 수 없다. xdg_wm_base는 장식 없는 폴백 경로에서만 쓴다.
    if (wl_display_roundtrip(display_) < 0) {
        NXT_LOG_ERROR(Platform, Window, "wayland roundtrip failed while binding globals");
        return false;
    }

    if (compositor_ == nullptr) {
        NXT_LOG_ERROR(Platform, Window, "required wayland global is missing: compositor");
        return false;
    }

    surface_ = wl_compositor_create_surface(compositor_);
    if (surface_ == nullptr) {
        NXT_LOG_ERROR(Platform, Window, "wl_compositor_create_surface failed");
        return false;
    }
    wl_surface_add_listener(surface_, &kSurfaceListener, this);

    // 장식이 있는 창이 기본이다. libdecor를 쓸 수 없는 환경에서는 장식 없이 계속한다.
    if (initializeDecorated()) {
        NXT_LOG_INFO(Platform, Window, "wayland window ready: {}x{} (logical {}x{}, scale {}, libdecor)", width(),
                     height(), logicalWidth_, logicalHeight_, scale_);
        return true;
    }

    // libdecor가 표면에 xdg 역할을 붙인 뒤(map) 실패하면 무장식으로 되돌릴 수 없다.
    // 역할을 붙이기 전에 실패한 경우에만 폴백한다.
    if (frame_ != nullptr) {
        return false;
    }

    NXT_LOG_WARN(Platform, Window, "libdecor unavailable; continuing without window decorations");
    if (!initializeUndecorated()) {
        return false;
    }

    NXT_LOG_INFO(Platform, Window, "wayland window ready: {}x{} (logical {}x{}, scale {}, xdg-shell)", width(),
                 height(), logicalWidth_, logicalHeight_, scale_);
    return true;
}

bool WaylandWindow::initializeDecorated() {
    decor_ = libdecor_new(display_, &kDecorInterface);
    if (decor_ == nullptr) {
        return false;
    }

    frame_ = libdecor_decorate(decor_, surface_, &kFrameInterface, this);
    if (frame_ == nullptr) {
        NXT_LOG_WARN(Platform, Window, "libdecor_decorate failed");
        libdecor_unref(decor_);
        decor_ = nullptr;
        return false;
    }

    libdecor_frame_set_title(frame_, title_.c_str());
    libdecor_frame_set_app_id(frame_, "nxt.sandbox");

    // map이 첫 wl_surface commit까지 한다. 이 commit 뒤에 configure가 온다.
    // 여기서부터 표면은 xdg_toplevel 역할을 가지므로 무장식으로 폴백할 수 없다.
    libdecor_frame_map(frame_);

    // configure와 ack는 libdecor가 처리하고 frameConfigure 콜백으로 크기만 받는다.
    const auto deadline = std::chrono::steady_clock::now() + kDecorConfigureTimeout;
    while (!configured_ && !closed_ && (std::chrono::steady_clock::now() < deadline)) {
        if (libdecor_dispatch(decor_, kDecorDispatchSliceMs) < 0) {
            NXT_LOG_ERROR(Platform, Window, "libdecor dispatch failed while waiting for initial configure");
            return false;
        }
        // libdecor는 자기 큐만 디스패치한다. roundtrip은 기본 큐을 flush·read·dispatch하므로
        // registry·output·seat 이벤트가 여기서 처리된다. dispatch_pending만으로는 소켓에서
        // 새로 읽어오지 못해 seat capabilities/keyboard enter를 놓친다.
        if (wl_display_roundtrip(display_) < 0) {
            NXT_LOG_ERROR(Platform, Window, "wayland roundtrip failed while waiting for initial configure");
            return false;
        }
    }

    if (closed_) {
        NXT_LOG_ERROR(Platform, Window, "wayland window closed before initial configure");
        return false;
    }
    if (!configured_) {
        NXT_LOG_ERROR(Platform, Window, "libdecor initial configure was not received");
        return false;
    }

    return true;
}

bool WaylandWindow::initializeUndecorated() {
    if (wmBase_ == nullptr) {
        NXT_LOG_ERROR(Platform, Window, "xdg_wm_base is missing; cannot create an undecorated window");
        return false;
    }

    xdgSurface_ = xdg_wm_base_get_xdg_surface(wmBase_, surface_);
    if (xdgSurface_ == nullptr) {
        NXT_LOG_ERROR(Platform, Window, "xdg_wm_base_get_xdg_surface failed");
        return false;
    }
    xdg_surface_add_listener(xdgSurface_, &kXdgSurfaceListener, this);

    toplevel_ = xdg_surface_get_toplevel(xdgSurface_);
    if (toplevel_ == nullptr) {
        NXT_LOG_ERROR(Platform, Window, "xdg_surface_get_toplevel failed");
        return false;
    }
    xdg_toplevel_add_listener(toplevel_, &kToplevelListener, this);
    xdg_toplevel_set_title(toplevel_, title_.c_str());
    xdg_toplevel_set_app_id(toplevel_, "nxt.sandbox");

    // xdg_surface.configure는 첫 wl_surface commit 이후에 온다. configure를 받고
    // ack해야 buffer를 붙일 수 있으므로, 창을 넘기기 전에 여기서 기다린다.
    wl_surface_commit(surface_);
    for (int attempt = 0; (attempt < kInitialConfigureRoundtrips) && !configured_ && !closed_; ++attempt) {
        if (wl_display_roundtrip(display_) < 0) {
            NXT_LOG_ERROR(Platform, Window, "wayland roundtrip failed while waiting for initial configure");
            return false;
        }
    }

    if (closed_) {
        NXT_LOG_ERROR(Platform, Window, "wayland window closed before initial configure");
        return false;
    }
    if (!configured_) {
        NXT_LOG_ERROR(Platform, Window, "wayland initial configure was not received");
        return false;
    }

    return true;
}

NativeWindow WaylandWindow::native() const noexcept {
    // Wayland의 Vulkan surface는 wl_display와 wl_surface를 함께 요구한다.
    // NativeWindow가 그 두 포인터를 그대로 전달한다 (window.hpp).
    return NativeWindow{surface_, display_};
}

std::uint32_t WaylandWindow::width() const noexcept {
    // xdg_toplevel configure는 논리 크기를 준다. swapchain은 buffer 픽셀을 요구하므로
    // 정수 scale을 곱한다. fractional scale은 이 범위에서 지원하지 않는다.
    return logicalWidth_ * static_cast<std::uint32_t>(scale_);
}

std::uint32_t WaylandWindow::height() const noexcept {
    return logicalHeight_ * static_cast<std::uint32_t>(scale_);
}

bool WaylandWindow::isOpen() const noexcept {
    return !closed_;
}

void WaylandWindow::pollEvents() {
    if ((display_ == nullptr) || closed_) {
        return;
    }

    // 누적량과 엣지는 프레임마다 새로 센다. keyDown/mouseButtonDown은 눌린 동안 유지된다.
    input_.mouseDeltaX = 0.0f;
    input_.mouseDeltaY = 0.0f;
    input_.wheelDelta = 0.0f;
    input_.keyPressed.fill(false);
    input_.mouseButtonPressed.fill(false);

    if (decor_ != nullptr) {
        // libdecor가 소켓을 읽고 자기 큐(private queue)를 디스패치한다. timeout 0이라
        // 프레임을 막지 않는다. libdecor이 읽은 소켓 데이터에는 default 큐(seat/
        // keyboard/pointer/registry) 이벤트도 섞여 있으므로, libdecor_dispatch 뒤에
        // dispatch_pending으로 default 큐를 비우면 된다. 별도 prepare_read를 하면
        // libdecor의 prepare_read_queue와 충돌한다.
        if (libdecor_dispatch(decor_, 0) < 0) {
            NXT_LOG_ERROR(Platform, Window, "libdecor dispatch failed");
            closed_ = true;
            return;
        }

        // libdecor가 소켓을 이미 읽었으므로, default 큐에 들어온 이벤트만 디스패치한다.
        if (wl_display_dispatch_pending(display_) < 0) {
            NXT_LOG_ERROR(Platform, Window, "wayland dispatch_pending failed");
            closed_ = true;
            return;
        }

        // 콜백에서 만든 요청(get_keyboard, lock_pointer 등)을 즉시 서버로 보낸다.
        // libdecor_dispatch의 flush는 다음 프레임이라 요청이 한 프레임 늦게 도착한다.
        if ((wl_display_flush(display_) < 0) && (errno != EAGAIN)) {
            NXT_LOG_ERROR(Platform, Window, "wayland flush failed: errno={}", errno);
            closed_ = true;
        }
        return;
    }

    // 이미 읽은 이벤트를 먼저 처리한다. 여기서 configure/close 콜백이 불린다.
    if (wl_display_dispatch_pending(display_) < 0) {
        NXT_LOG_ERROR(Platform, Window, "wayland dispatch_pending failed");
        closed_ = true;
        return;
    }

    // prepare_read → flush → poll(0) → read_events/cancel_read 순서를 지켜야
    // 이벤트를 기다리며 프레임을 막지 않는다. 다른 스레드가 읽기 준비 중이면
    // (단일 스레드 전제에서는 발생하지 않는다) 이번 프레임은 건너뛴다.
    if (wl_display_prepare_read(display_) != 0) {
        return;
    }

    if ((wl_display_flush(display_) < 0) && (errno != EAGAIN)) {
        wl_display_cancel_read(display_);
        NXT_LOG_ERROR(Platform, Window, "wayland flush failed: errno={}", errno);
        closed_ = true;
        return;
    }

    pollfd descriptor{};
    descriptor.fd = wl_display_get_fd(display_);
    descriptor.events = POLLIN;

    // timeout 0: 이벤트가 없으면 즉시 돌아간다. 메인 프레임을 무기한 막지 않는다.
    const int ready = ::poll(&descriptor, 1, 0);
    if (ready < 0) {
        wl_display_cancel_read(display_);
        if (errno != EINTR) {
            NXT_LOG_ERROR(Platform, Window, "wayland poll failed: errno={}", errno);
            closed_ = true;
        }
        return;
    }

    if ((ready == 0) || ((descriptor.revents & POLLIN) == 0)) {
        wl_display_cancel_read(display_);
        if ((descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
            NXT_LOG_ERROR(Platform, Window, "wayland display disconnected");
            closed_ = true;
        }
        return;
    }

    if (wl_display_read_events(display_) < 0) {
        NXT_LOG_ERROR(Platform, Window, "wayland read_events failed");
        closed_ = true;
        return;
    }
    if (wl_display_dispatch_pending(display_) < 0) {
        NXT_LOG_ERROR(Platform, Window, "wayland dispatch_pending after read failed");
        closed_ = true;
    }
}

void WaylandWindow::destroyWaylandObjects() noexcept {
    // 입력 프록시를 먼저 정리한다. 잠금 → 상대 포인터 → 포인터 → 키보드 → 좌석 순서다.
    releasePointerLock();
    if (relativePointer_ != nullptr) {
        zwp_relative_pointer_v1_destroy(relativePointer_);
        relativePointer_ = nullptr;
    }
    if (keyboard_ != nullptr) {
        wl_keyboard_destroy(keyboard_);
        keyboard_ = nullptr;
    }
    if (pointer_ != nullptr) {
        wl_pointer_destroy(pointer_);
        pointer_ = nullptr;
    }
    if (seat_ != nullptr) {
        wl_seat_destroy(seat_);
        seat_ = nullptr;
    }
    if (relativePointerManager_ != nullptr) {
        zwp_relative_pointer_manager_v1_destroy(relativePointerManager_);
        relativePointerManager_ = nullptr;
    }
    if (pointerConstraints_ != nullptr) {
        zwp_pointer_constraints_v1_destroy(pointerConstraints_);
        pointerConstraints_ = nullptr;
    }

    // Surface → Wayland 객체 → 전역 → display 연결 순서로 정리한다.
    // graphics 계층의 VkSurfaceKHR는 Engine이 이 창보다 먼저 파괴한다.
    for (const auto& binding : outputs_) {
        if (binding->output != nullptr) {
            wl_output_destroy(binding->output);
        }
    }
    outputs_.clear();
    currentOutput_ = nullptr;

    // libdecor가 xdg_surface/toplevel과 장식 subsurface를 소유한다. wl_surface보다
    // 먼저 정리해야 한다.
    if (frame_ != nullptr) {
        libdecor_frame_unref(frame_);
        frame_ = nullptr;
    }
    if (decor_ != nullptr) {
        libdecor_unref(decor_);
        decor_ = nullptr;
    }

    if (toplevel_ != nullptr) {
        xdg_toplevel_destroy(toplevel_);
        toplevel_ = nullptr;
    }
    if (xdgSurface_ != nullptr) {
        xdg_surface_destroy(xdgSurface_);
        xdgSurface_ = nullptr;
    }
    if (surface_ != nullptr) {
        wl_surface_destroy(surface_);
        surface_ = nullptr;
    }
    if (wmBase_ != nullptr) {
        xdg_wm_base_destroy(wmBase_);
        wmBase_ = nullptr;
    }
    if (compositor_ != nullptr) {
        wl_compositor_destroy(compositor_);
        compositor_ = nullptr;
    }
    if (registry_ != nullptr) {
        wl_registry_destroy(registry_);
        registry_ = nullptr;
    }
    if (display_ != nullptr) {
        wl_display_flush(display_);
        wl_display_disconnect(display_);
        display_ = nullptr;
    }
}

} // namespace nxt::platform::wayland
