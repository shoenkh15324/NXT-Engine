#pragma once

#include <memory>
#include <nxt/ui/ui_backend.hpp>

namespace nxt::ui {

class ImGuiBackend final : public UiBackend {
public:
    ImGuiBackend();
    ~ImGuiBackend() override;

    ImGuiBackend(const ImGuiBackend&) = delete;
    ImGuiBackend& operator=(const ImGuiBackend&) = delete;

    [[nodiscard]]
    bool initialize(const UiBackendDesc& desc) override;

    [[nodiscard]]
    const UiFontAtlas& fontAtlas() const noexcept override;

    void beginFrame(const UiFrameInput& input) override;
    void buildDrawData(UiDrawData& out) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nxt::ui
