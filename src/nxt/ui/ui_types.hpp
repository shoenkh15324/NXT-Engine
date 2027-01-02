#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace nxt::ui {

/// @brief UI 텍스처 참조 핸들이다.
struct UiTextureId {
    std::uint64_t value{0};

    [[nodiscard]]
    static constexpr bool valid() noexcept {
        return true;
    }

    [[nodiscard]]
    friend constexpr bool operator==(UiTextureId, UiTextureId) = default;
};

/// @brief UI 정점 하나이다. ImGui 정점과 같은 20바이트 배치를 쓴다.
struct UiVertex {
    float x{0.0f};
    float y{0.0f};
    float u{0.0f};
    float v{0.0f};
    std::uint32_t color{0xFFFFFFFFu};
};

static_assert(sizeof(UiVertex) == 20, "UiVertex는 20바이트여야 한다.");

/// @brief 픽셀 단위 UI scissor 사각형이다.
struct UiClipRect {
    std::int32_t x{0};
    std::int32_t y{0};
    std::int32_t width{0};
    std::int32_t height{0};
};

/// @brief UI draw 명령 하나이다.
struct UiDrawCommand {
    std::uint32_t indexCount{0};
    std::uint32_t indexOffset{0};
    std::uint32_t vertexOffset{0};
    UiTextureId texture{};
    UiClipRect clip{};
};

/// @brief 한 프레임에 그릴 중립 UI draw 데이터이다.
struct UiDrawData {
    std::vector<UiVertex> vertices{};
    std::vector<std::uint32_t> indices{};
    std::vector<UiDrawCommand> commands{};
    std::uint32_t displayWidth{0};
    std::uint32_t displayHeight{0};
    float contentScale{1.0f};

    void clear() noexcept {
        vertices.clear();
        indices.clear();
        commands.clear();
    }

    [[nodiscard]]
    bool empty() const noexcept {
        return commands.empty() || vertices.empty() || indices.empty();
    }
};

/// @brief UI 계층에 넘기는 한 프레임 입력이다.
struct UiFrameInput {
    std::uint32_t displayWidth{0};
    std::uint32_t displayHeight{0};
    float contentScale{1.0f};
    float deltaSeconds{1.0f / 60.0f};
    float mouseX{0.0f};
    float mouseY{0.0f};
    std::array<bool, 3> mouseDown{false, false, false};
    float wheelDelta{0.0f};
};

/// @brief clip rect를 화면 밖으로 잘라 0 이상의 픽셀 사각형으로 만든다.
[[nodiscard]]
inline UiClipRect clampUiClipRect(const UiClipRect& clip, std::uint32_t width, std::uint32_t height) noexcept {
    const std::int32_t x0 = std::clamp(clip.x, 0, static_cast<std::int32_t>(width));
    const std::int32_t y0 = std::clamp(clip.y, 0, static_cast<std::int32_t>(height));
    const std::int32_t x1 = std::clamp(clip.x + clip.width, 0, static_cast<std::int32_t>(width));
    const std::int32_t y1 = std::clamp(clip.y + clip.height, 0, static_cast<std::int32_t>(height));
    return UiClipRect{x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

} // namespace nxt::ui
