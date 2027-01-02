#include <algorithm>
#include <cmath>
#include <cstring>
#include <imgui.h>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/ui/backends/imgui/imgui_backend.hpp>

namespace nxt::ui {

struct ImGuiBackend::Impl {
    ImGuiContext* context{nullptr};
    UiFontAtlas fontAtlas{};
    UiFrameInput input{};
    float contentScale{1.0f};

    ~Impl() {
        if (context != nullptr) {
            ImGui::SetCurrentContext(context);
            ImGui::DestroyContext(context);
            context = nullptr;
        }
    }
};

ImGuiBackend::ImGuiBackend() : impl_(std::make_unique<Impl>()) {}

ImGuiBackend::~ImGuiBackend() = default;

bool ImGuiBackend::initialize(const UiBackendDesc& desc) {
    if (impl_->context != nullptr) {
        ImGui::SetCurrentContext(impl_->context);
        ImGui::DestroyContext(impl_->context);
    }
    impl_->context = ImGui::CreateContext();
    if (impl_->context == nullptr) {
        NXT_LOG_ERROR(UI, Backend, "imgui context creation failed");
        return false;
    }
    ImGui::SetCurrentContext(impl_->context);

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    impl_->contentScale = std::max(0.1f, desc.contentScale);

    ImFont* font = nullptr;
    if (!desc.fontPath.empty()) {
        ImFontConfig config{};
        config.SizePixels = desc.baseFontSize * impl_->contentScale;
        font = io.Fonts->AddFontFromFileTTF(desc.fontPath.c_str(), config.SizePixels, nullptr,
                                            io.Fonts->GetGlyphRangesKorean());

        if (font == nullptr) {
            NXT_LOG_WARN(UI, Backend, "font load failed, falling back to default font: {}", desc.fontPath);
        }
    }
    if (font == nullptr) {
        io.Fonts->AddFontDefault();
    }

    unsigned char* pixels = nullptr;
    int width = 0;
    int height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    if ((pixels == nullptr) || (width <= 0) || (height <= 0)) {
        NXT_LOG_ERROR(UI, Backend, "font atlas generation failed");
        return false;
    }
    impl_->fontAtlas.width = static_cast<std::uint32_t>(width);
    impl_->fontAtlas.height = static_cast<std::uint32_t>(height);
    impl_->fontAtlas.rgba.assign(pixels, pixels + static_cast<std::size_t>(width) * height * 4u);
    io.Fonts->SetTexID(ImTextureID{0});
    return impl_->fontAtlas.valid();
}

const UiFontAtlas& ImGuiBackend::fontAtlas() const noexcept {
    return impl_->fontAtlas;
}

void ImGuiBackend::beginFrame(const UiFrameInput& input) {
    if (impl_->context == nullptr) {
        return;
    }
    ImGui::SetCurrentContext(impl_->context);
    impl_->input = input;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(static_cast<float>(input.displayWidth), static_cast<float>(input.displayHeight));
    io.DeltaTime = std::max(0.0001f, input.deltaSeconds);
    io.MousePos = ImVec2(input.mouseX, input.mouseY);
    for (std::size_t i = 0; i < input.mouseDown.size(); ++i) {
        io.MouseDown[i] = input.mouseDown[i];
    }
    io.MouseWheel = input.wheelDelta;

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(260.0f, 84.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("NXT UI")) {
        ImGui::Text("UI adapter ready");
        ImGui::Text("Display %.0fx%.0f scale %.2f", static_cast<double>(input.displayWidth),
                    static_cast<double>(input.displayHeight), static_cast<double>(input.contentScale));
    }
    ImGui::End();
}

void ImGuiBackend::buildDrawData(UiDrawData& out) {
    out.clear();
    if (impl_->context == nullptr) {
        return;
    }
    ImGui::SetCurrentContext(impl_->context);
    ImGui::Render();
    const ImDrawData* drawData = ImGui::GetDrawData();
    if (drawData == nullptr) {
        return;
    }
    out.displayWidth = static_cast<std::uint32_t>(drawData->DisplaySize.x);
    out.displayHeight = static_cast<std::uint32_t>(drawData->DisplaySize.y);
    out.contentScale = impl_->contentScale;

    std::uint32_t baseVertex = 0;
    std::uint32_t baseIndex = 0;
    for (const ImDrawList* list : drawData->CmdLists) {
        for (const ImDrawVert& vertex : list->VtxBuffer) {
            out.vertices.push_back(UiVertex{
                vertex.pos.x,
                vertex.pos.y,
                vertex.uv.x,
                vertex.uv.y,
                vertex.col,
            });
        }
        for (const ImDrawIdx index : list->IdxBuffer) {
            out.indices.push_back(static_cast<std::uint32_t>(index));
        }
        for (const ImDrawCmd& command : list->CmdBuffer) {
            if (command.UserCallback != nullptr) {
                continue;
            }
            UiClipRect clip{
                static_cast<std::int32_t>(std::floor(command.ClipRect.x)),
                static_cast<std::int32_t>(std::floor(command.ClipRect.y)),
                static_cast<std::int32_t>(std::ceil(command.ClipRect.z - command.ClipRect.x)),
                static_cast<std::int32_t>(std::ceil(command.ClipRect.w - command.ClipRect.y)),
            };
            clip = clampUiClipRect(clip, out.displayWidth, out.displayHeight);
            if ((clip.width <= 0) || (clip.height <= 0) || (command.ElemCount == 0)) {
                continue;
            }
            out.commands.push_back(UiDrawCommand{
                .indexCount = static_cast<std::uint32_t>(command.ElemCount),
                .indexOffset = baseIndex + static_cast<std::uint32_t>(command.IdxOffset),
                .vertexOffset = baseVertex + static_cast<std::uint32_t>(command.VtxOffset),
                .texture = UiTextureId{0},
                .clip = clip,
            });
        }
        baseVertex += static_cast<std::uint32_t>(list->VtxBuffer.Size);
        baseIndex += static_cast<std::uint32_t>(list->IdxBuffer.Size);
    }
}

} // namespace nxt::ui
