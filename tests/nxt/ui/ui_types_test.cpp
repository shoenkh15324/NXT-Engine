#include <doctest/doctest.h>
#include <nxt/ui/ui_types.hpp>

TEST_CASE("ui::clampUiClipRect clips to framebuffer bounds") {
    const nxt::ui::UiClipRect clipped = nxt::ui::clampUiClipRect(nxt::ui::UiClipRect{-10, -5, 130, 90}, 100, 80);
    CHECK(clipped.x == 0);
    CHECK(clipped.y == 0);
    CHECK(clipped.width == 100);
    CHECK(clipped.height == 80);
}

TEST_CASE("ui::UiDrawData reports empty when no commands exist") {
    nxt::ui::UiDrawData data{};
    data.vertices.push_back(nxt::ui::UiVertex{});
    data.indices.push_back(0);
    CHECK(data.empty());
    data.commands.push_back(nxt::ui::UiDrawCommand{.indexCount = 1});
    CHECK_FALSE(data.empty());
}
