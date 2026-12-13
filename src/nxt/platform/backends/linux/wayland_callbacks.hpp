#pragma once

// Wayland C 콜백 구조체 정의이다. wayland_window/event_pump/input 세 구현 파일이
// 공유하므로 내부 헤더에 둔다 (WaylandWindow의 friend).

#include <libdecor.h>
#include <nxt/platform/backends/linux/wayland_window.hpp>

// 리스너 테이블 extern 선언용 전방선언이다. 반드시 전역에서 선언해
// 전역 C 타입(libdecor·wayland-client)을 가리키게 한다.
struct libdecor_frame_interface;
struct libdecor_interface;
struct wl_keyboard_listener;
struct wl_output_listener;
struct wl_pointer_listener;
struct wl_registry_listener;
struct wl_seat_listener;
struct wl_surface_listener;
struct xdg_surface_listener;
struct xdg_toplevel_listener;
struct xdg_wm_base_listener;
struct zwp_locked_pointer_v1_listener;
struct zwp_relative_pointer_v1_listener;

namespace nxt::platform::wayland {

/**
 * @brief Wayland C 콜백을 WaylandWindow의 private 상태에 연결한다.
 *
 * Wayland는 콜백마다 void* 데이터를 넘기므로, 이 구조체를 friend로 선언해
 * WaylandWindow의 상태를 직접 갱신한다. 리스너 구조체의 함수 포인터는 아래
 * 익명 namespace 상수에서 이 함수들을 가리킨다.
 */
struct WaylandCallbacks {
    static void global(void* data, wl_registry* registry, std::uint32_t name, const char* interface,
                       std::uint32_t version);
    static void globalRemove(void* data, wl_registry* registry, std::uint32_t name);
    static void ping(void* data, xdg_wm_base* wmBase, std::uint32_t serial);
    static void xdgSurfaceConfigure(void* data, xdg_surface* surface, std::uint32_t serial);
    static void toplevelConfigure(void* data, xdg_toplevel* toplevel, std::int32_t width, std::int32_t height,
                                  wl_array* states);
    static void toplevelClose(void* data, xdg_toplevel* toplevel);
    static void surfaceEnter(void* data, wl_surface* surface, wl_output* output);
    static void surfaceLeave(void* data, wl_surface* surface, wl_output* output);
    static void outputScale(void* data, wl_output* output, std::int32_t factor);
    static void outputGeometry(void* data, wl_output* output, std::int32_t x, std::int32_t y,
                               std::int32_t physicalWidth, std::int32_t physicalHeight, std::int32_t subpixel,
                               const char* make, const char* model, std::int32_t transform);
    static void outputMode(void* data, wl_output* output, std::uint32_t flags, std::int32_t width, std::int32_t height,
                           std::int32_t refresh);
    static void outputDone(void* data, wl_output* output);

    // libdecor 경로의 콜백이다. libdecor가 xdg_surface/xdg_toplevel을 소유한다.
    static void decorError(libdecor* context, libdecor_error error, const char* message);
    static void frameConfigure(libdecor_frame* frame, libdecor_configuration* configuration, void* data);
    static void frameClose(libdecor_frame* frame, void* data);
    static void frameCommit(libdecor_frame* frame, void* data);

    // 3-A5 입력 콜백이다.
    static void seatCapabilities(void* data, wl_seat* seat, std::uint32_t capabilities);
    static void seatName(void* data, wl_seat* seat, const char* name);
    static void keyboardKeymap(void* data, wl_keyboard* keyboard, std::uint32_t format, std::int32_t fd,
                               std::uint32_t size);
    static void keyboardEnter(void* data, wl_keyboard* keyboard, std::uint32_t serial, wl_surface* surface,
                              wl_array* keys);
    static void keyboardLeave(void* data, wl_keyboard* keyboard, std::uint32_t serial, wl_surface* surface);
    static void keyboardKey(void* data, wl_keyboard* keyboard, std::uint32_t serial, std::uint32_t time,
                            std::uint32_t key, std::uint32_t state);
    static void keyboardModifiers(void* data, wl_keyboard* keyboard, std::uint32_t serial, std::uint32_t modsDepressed,
                                  std::uint32_t modsLatched, std::uint32_t modsLocked, std::uint32_t group);
    static void pointerEnter(void* data, wl_pointer* pointer, std::uint32_t serial, wl_surface* surface,
                             wl_fixed_t surfaceX, wl_fixed_t surfaceY);
    static void pointerLeave(void* data, wl_pointer* pointer, std::uint32_t serial, wl_surface* surface);
    static void pointerMotion(void* data, wl_pointer* pointer, std::uint32_t time, wl_fixed_t surfaceX,
                              wl_fixed_t surfaceY);
    static void pointerButton(void* data, wl_pointer* pointer, std::uint32_t serial, std::uint32_t time,
                              std::uint32_t button, std::uint32_t state);
    static void pointerAxis(void* data, wl_pointer* pointer, std::uint32_t time, std::uint32_t axis, wl_fixed_t value);
    static void relativePointerMotion(void* data, zwp_relative_pointer_v1* relativePointer, std::uint32_t utimeHi,
                                      std::uint32_t utimeLo, wl_fixed_t dx, wl_fixed_t dy, wl_fixed_t dxUnaccel,
                                      wl_fixed_t dyUnaccel);
    static void lockedPointerLocked(void* data, zwp_locked_pointer_v1* lockedPointer);
    static void lockedPointerUnlocked(void* data, zwp_locked_pointer_v1* lockedPointer);
};

// 리스너 테이블 정의는 wayland_window.cpp에 두고, 콜백 구현 파일들이 참조한다.
extern const wl_registry_listener kRegistryListener;
extern const xdg_wm_base_listener kWmBaseListener;
extern const xdg_surface_listener kXdgSurfaceListener;
extern const xdg_toplevel_listener kToplevelListener;
extern const wl_surface_listener kSurfaceListener;
extern const wl_output_listener kOutputListener;
extern libdecor_interface kDecorInterface;
extern libdecor_frame_interface kFrameInterface;
extern const wl_seat_listener kSeatListener;
extern const wl_keyboard_listener kKeyboardListener;
extern const wl_pointer_listener kPointerListener;
extern const zwp_relative_pointer_v1_listener kRelativePointerListener;
extern const zwp_locked_pointer_v1_listener kLockedPointerListener;

} // namespace nxt::platform::wayland
