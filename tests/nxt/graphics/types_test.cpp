#include <doctest/doctest.h>
#include <nxt/graphics/rhi/common/types.hpp>

using namespace nxt::graphics::rhi;

TEST_SUITE("graphics::rhi::Extent3D") {

    TEST_CASE("기본 생성은 깊이 1이다") {
        const Extent3D extent{};
        CHECK(extent.width == 0u);
        CHECK(extent.height == 0u);
        CHECK(extent.depth == 1u);
    }

    TEST_CASE("2차원 초기화는 깊이 1을 유지한다") {
        const Extent3D extent{640u, 480u};
        CHECK(extent.width == 640u);
        CHECK(extent.height == 480u);
        CHECK(extent.depth == 1u);
    }

    TEST_CASE("3차원 초기화는 깊이를 지정한다") {
        const Extent3D extent{32u, 32u, 32u};
        CHECK(extent.width == 32u);
        CHECK(extent.height == 32u);
        CHECK(extent.depth == 32u);
    }
}

TEST_SUITE("graphics::rhi::Offset3D") {

    TEST_CASE("기본 생성은 원점이다") {
        const Offset3D offset{};
        CHECK(offset.x == 0u);
        CHECK(offset.y == 0u);
        CHECK(offset.z == 0u);
    }

    TEST_CASE("깊이 위치를 지정한다") {
        const Offset3D offset{1u, 2u, 3u};
        CHECK(offset.x == 1u);
        CHECK(offset.y == 2u);
        CHECK(offset.z == 3u);
    }
}
