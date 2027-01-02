#include <nxt/ui/backends/imgui/imgui_backend.hpp>
#include <nxt/ui/ui_backend.hpp>

namespace nxt::ui {

std::unique_ptr<UiBackend> createDefaultUiBackend() {
#if NXT_USE_UI
    return std::make_unique<ImGuiBackend>();
#else
    return nullptr;
#endif
}

} // namespace nxt::ui
