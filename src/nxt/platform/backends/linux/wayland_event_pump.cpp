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

/// @brief wl_output.scale을 받기 위해 바인딩하는 최대 버전이다.
constexpr std::uint32_t kMaxOutputVersion = 2;

/// @brief compositor 버전 3의 wl_surface.set_buffer_scale을 쓰기 위해 4까지 바인딩한다.
constexpr std::uint32_t kMaxCompositorVersion = 4;

/// @brief wl_surface.set_buffer_scale이 추가된 compositor 버전이다.
constexpr std::uint32_t kBufferScaleSinceVersion = 3;

} // namespace

void WaylandWindow::applyOutputScale(wl_output* output) noexcept {
    for (const auto& binding : outputs_) {
        if (binding->output == output) {
            applyScale(binding->scale);
            return;
        }
    }
}

void WaylandWindow::applyScale(std::int32_t scale) noexcept {
    // set_buffer_scale은 compositor 버전 3부터다. 그보다 낮은 compositor에서는
    // 배율을 바꿀 수 없으므로 1로 둔다. width()가 scale_을 곱하므로 여기서 값을
    // 바꾸지 않아야 buffer 크기와 어긋나지 않는다.
    if (compositorVersion_ < kBufferScaleSinceVersion) {
        return;
    }

    const std::int32_t normalized = (scale > 0) ? scale : 1;
    if ((normalized == scale_) || (surface_ == nullptr)) {
        return;
    }
    scale_ = normalized;
    // buffer scale을 바꾸면 다음 buffer의 픽셀 크기가 달라진다. Engine은 width()와
    // swapchain extent를 비교하므로 다음 프레임에서 재생성한다.
    wl_surface_set_buffer_scale(surface_, scale_);
    NXT_LOG_DEBUG(Platform, Window, "wayland buffer scale changed: {}", scale_);
}

// ---- WaylandCallbacks ----

void WaylandCallbacks::global(void* data, wl_registry* registry, std::uint32_t name, const char* interface,
                              std::uint32_t version) {
    auto* self = static_cast<WaylandWindow*>(data);

    if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
        const std::uint32_t bindVersion = std::min(version, kMaxCompositorVersion);
        self->compositor_ =
            static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, bindVersion));
        if (self->compositor_ != nullptr) {
            self->compositorVersion_ = bindVersion;
        }
        return;
    }

    if (std::strcmp(interface, xdg_wm_base_interface.name) == 0) {
        self->wmBase_ = static_cast<xdg_wm_base*>(wl_registry_bind(registry, name, &xdg_wm_base_interface, 1));
        if (self->wmBase_ != nullptr) {
            xdg_wm_base_add_listener(self->wmBase_, &kWmBaseListener, self);
        }
        return;
    }

    if (std::strcmp(interface, wl_seat_interface.name) == 0) {
        // 좌석은 버전 1로 묶는다. 필요한 것은 capabilities/keyboard/pointer뿐이고,
        // repeat_info·axis_discrete는 쓰지 않는다.
        self->seat_ = static_cast<wl_seat*>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
        if (self->seat_ != nullptr) {
            wl_seat_add_listener(self->seat_, &kSeatListener, self);
        }
        return;
    }

    if (std::strcmp(interface, zwp_relative_pointer_manager_v1_interface.name) == 0) {
        // 잠금 중 상대 이동을 받는다. 없으면 포인터가 창 안에 있는 동안만 회전한다.
        self->relativePointerManager_ = static_cast<zwp_relative_pointer_manager_v1*>(
            wl_registry_bind(registry, name, &zwp_relative_pointer_manager_v1_interface, 1));
        return;
    }

    if (std::strcmp(interface, zwp_pointer_constraints_v1_interface.name) == 0) {
        // 커서 잠금에 필요하다. compositor가 지원하지 않으면 폴백한다.
        self->pointerConstraints_ = static_cast<zwp_pointer_constraints_v1*>(
            wl_registry_bind(registry, name, &zwp_pointer_constraints_v1_interface, 1));
        return;
    }

    if (std::strcmp(interface, wl_output_interface.name) == 0) {
        // 출력마다 scale을 따로 받아 둔다. wl_surface.enter에서 어느 출력인지 알려 준다.
        auto binding = std::make_unique<WaylandWindow::OutputBinding>();
        binding->owner = self;
        binding->name = name;
        binding->output = static_cast<wl_output*>(
            wl_registry_bind(registry, name, &wl_output_interface, std::min(version, kMaxOutputVersion)));
        if (binding->output != nullptr) {
            wl_output_add_listener(binding->output, &kOutputListener, binding.get());
        }
        self->outputs_.push_back(std::move(binding));
    }
}

void WaylandCallbacks::globalRemove(void* data, wl_registry*, std::uint32_t name) {
    auto* self = static_cast<WaylandWindow*>(data);

    const auto found = std::find_if(self->outputs_.begin(), self->outputs_.end(),
                                    [name](const auto& binding) { return binding->name == name; });
    if (found == self->outputs_.end()) {
        return;
    }

    if (self->currentOutput_ == (*found)->output) {
        self->currentOutput_ = nullptr;
    }
    if ((*found)->output != nullptr) {
        wl_output_destroy((*found)->output);
    }
    self->outputs_.erase(found);
}

void WaylandCallbacks::ping(void*, xdg_wm_base* wmBase, std::uint32_t serial) {
    // 응답하지 않으면 compositor가 클라이언트를 응답 없음으로 판단한다.
    xdg_wm_base_pong(wmBase, serial);
}

void WaylandCallbacks::xdgSurfaceConfigure(void* data, xdg_surface* surface, std::uint32_t serial) {
    auto* self = static_cast<WaylandWindow*>(data);
    // configure를 ack해야 다음 buffer를 붙일 수 있다. 크기는 이미
    // toplevelConfigure가 logicalWidth_/logicalHeight_에 반영했다.
    xdg_surface_ack_configure(surface, serial);
    self->configured_ = true;
}

void WaylandCallbacks::toplevelConfigure(void* data, xdg_toplevel*, std::int32_t width, std::int32_t height,
                                         wl_array*) {
    auto* self = static_cast<WaylandWindow*>(data);

    // 0은 "클라이언트가 정한다"는 뜻이다. 최소화로 해석하지 않고 이전 크기를 유지한다.
    if (width > 0) {
        self->logicalWidth_ = static_cast<std::uint32_t>(width);
    }
    if (height > 0) {
        self->logicalHeight_ = static_cast<std::uint32_t>(height);
    }

    NXT_LOG_DEBUG(Platform, Window, "wayland configure: {}x{} logical", self->logicalWidth_, self->logicalHeight_);
}

void WaylandCallbacks::toplevelClose(void* data, xdg_toplevel*) {
    auto* self = static_cast<WaylandWindow*>(data);
    self->closed_ = true;
    NXT_LOG_INFO(Platform, Window, "wayland close requested");
}

void WaylandCallbacks::surfaceEnter(void* data, wl_surface*, wl_output* output) {
    auto* self = static_cast<WaylandWindow*>(data);
    self->currentOutput_ = output;
    self->applyOutputScale(output);
}

void WaylandCallbacks::surfaceLeave(void* data, wl_surface*, wl_output* output) {
    auto* self = static_cast<WaylandWindow*>(data);
    if (self->currentOutput_ == output) {
        self->currentOutput_ = nullptr;
    }
}

void WaylandCallbacks::outputScale(void* data, wl_output*, std::int32_t factor) {
    auto* binding = static_cast<WaylandWindow::OutputBinding*>(data);
    binding->scale = (factor > 0) ? factor : 1;

    if ((binding->owner != nullptr) && (binding->owner->currentOutput_ == binding->output)) {
        binding->owner->applyScale(binding->scale);
    }
}

// geometry/mode/done은 지금 범위에서 쓰지 않는다. 리스너 구조체를 채우기 위해 둔다.
void WaylandCallbacks::outputGeometry(void*, wl_output*, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                                      std::int32_t, const char*, const char*, std::int32_t) {}

void WaylandCallbacks::outputMode(void*, wl_output*, std::uint32_t, std::int32_t, std::int32_t, std::int32_t) {}

void WaylandCallbacks::outputDone(void*, wl_output*) {}

void WaylandCallbacks::decorError(libdecor*, libdecor_error error, const char* message) {
    // 창을 계속 쓸 수 있는 오류도 있으므로 닫지 않고 원인만 남긴다.
    NXT_LOG_ERROR(Platform, Window, "libdecor error {}: {}", static_cast<int>(error),
                  (message != nullptr) ? message : "(no message)");
}

void WaylandCallbacks::frameConfigure(libdecor_frame* frame, libdecor_configuration* configuration, void* data) {
    auto* self = static_cast<WaylandWindow*>(data);

    int width = 0;
    int height = 0;
    // 크기가 없는 configure(최소화 등)는 이전 논리 크기를 유지한다.
    if (!libdecor_configuration_get_content_size(configuration, frame, &width, &height)) {
        width = static_cast<int>(self->logicalWidth_);
        height = static_cast<int>(self->logicalHeight_);
    }
    // 0은 "클라이언트가 정한다"는 뜻이다. 최소화로 해석하지 않고 이전 크기를 유지한다.
    if (width <= 0) {
        width = static_cast<int>(self->logicalWidth_);
    }
    if (height <= 0) {
        height = static_cast<int>(self->logicalHeight_);
    }

    // content 크기는 장식을 뺀 표면 크기다. Vulkan이 그리는 영역과 같으므로 그대로 쓴다.
    // commit이 configure ack를 겸한다. 이걸 빠뜨리면 buffer를 붙일 수 없다.
    libdecor_state* state = libdecor_state_new(width, height);
    libdecor_frame_commit(frame, state, configuration);
    libdecor_state_free(state);

    self->logicalWidth_ = static_cast<std::uint32_t>(width);
    self->logicalHeight_ = static_cast<std::uint32_t>(height);
    self->configured_ = true;

    NXT_LOG_DEBUG(Platform, Window, "libdecor configure: {}x{} content", width, height);
}

void WaylandCallbacks::frameClose(libdecor_frame*, void* data) {
    auto* self = static_cast<WaylandWindow*>(data);
    self->closed_ = true;
    NXT_LOG_INFO(Platform, Window, "wayland close requested");
}

void WaylandCallbacks::frameCommit(libdecor_frame*, void* data) {
    // 동기 subsurface로 장식을 그리는 플러그인은 메인 표면 commit을 요구한다.
    // buffer를 새로 붙이지 않는 commit이라 표면 상태만 갱신된다.
    auto* self = static_cast<WaylandWindow*>(data);
    wl_surface_commit(self->surface_);
}

} // namespace nxt::platform::wayland
