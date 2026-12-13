#include <doctest/doctest.h>
#include <nxt/renderer/texture/texture_registry.hpp>

TEST_CASE("TextureRegistry는 예약 핸들을 find에서 숨기고 예약 수를 센다") {
    nxt::renderer::TextureRegistry registry;

    const nxt::renderer::TextureHandle handle = registry.reserve();
    REQUIRE(handle.valid());
    CHECK(registry.contains(handle));
    CHECK(registry.find(handle) == nullptr);
    CHECK(registry.stats().count == 0);
    CHECK(registry.stats().reserved == 1);
    CHECK(registry.stats().gpuBytes == 0);
}
