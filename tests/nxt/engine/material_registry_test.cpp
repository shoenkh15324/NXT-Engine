#include <doctest/doctest.h>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_material.hpp>
#include <nxt/engine/material_registry.hpp>

namespace {

using nxt::assets::MaterialDesc;
using nxt::assets::MaterialHandle;
using nxt::engine::MaterialRegistry;

MaterialDesc makeDesc(const char* name) {
    return MaterialDesc{.name = name,
                        .baseColorFactor = {0.25f, 0.5f, 0.75f, 1.0f},
                        .metallic = 0.8f,
                        .roughness = 0.3f};
}

} // namespace

TEST_CASE("MaterialRegistry에 등록한 재질을 핸들로 찾는다") {
    MaterialRegistry registry;
    const MaterialHandle handle = registry.add(makeDesc("red"));

    REQUIRE(handle.valid());
    CHECK(registry.count() == 1);

    const MaterialDesc* found = registry.find(handle);
    REQUIRE(found != nullptr);
    CHECK(found->name == "red");
    CHECK(found->baseColorFactor[0] == doctest::Approx(0.25f));
    CHECK(found->metallic == doctest::Approx(0.8f));
    CHECK(found->roughness == doctest::Approx(0.3f));
}

TEST_CASE("해제한 재질 핸들은 거부된다") {
    MaterialRegistry registry;
    const MaterialHandle handle = registry.add(makeDesc("gone"));

    REQUIRE(registry.destroy(handle));
    CHECK_FALSE(registry.destroy(handle));
    CHECK(registry.find(handle) == nullptr);
    CHECK(registry.count() == 0);
}

TEST_CASE("슬롯을 재사용하면 세대가 올라가 이전 핸들은 거부된다") {
    MaterialRegistry registry;
    const MaterialHandle first = registry.add(makeDesc("first"));
    REQUIRE(registry.destroy(first));

    const MaterialHandle second = registry.add(makeDesc("second"));
    REQUIRE(second.valid());
    CHECK(second.index() == first.index());
    CHECK(second != first);
    CHECK(registry.find(first) == nullptr);
    REQUIRE(registry.find(second) != nullptr);
    CHECK(registry.find(second)->name == "second");
}

TEST_CASE("무효 핸들은 거부된다") {
    MaterialRegistry registry;
    CHECK(registry.find(MaterialHandle{}) == nullptr);
    CHECK_FALSE(registry.destroy(MaterialHandle{}));
}
