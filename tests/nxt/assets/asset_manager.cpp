#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/assets/asset_manager.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <string>
#include <utility>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetState;
using nxt::assets::CpuMesh;
using nxt::assets::CpuVertex;
using nxt::assets::gltf::GltfError;

int stateValue(AssetState state) {
    return static_cast<int>(state);
}

int errorValue(GltfError error) {
    return static_cast<int>(error);
}

CpuMesh makeMesh(float x) {
    CpuMesh mesh;
    mesh.vertices.push_back(CpuVertex{{x, 0.0f, 0.0f}, {0.0f, 0.0f}});
    mesh.indices.push_back(0u);
    mesh.bounds.min = {x, 0.0f, 0.0f};
    mesh.bounds.max = {x, 0.0f, 0.0f};
    return mesh;
}

} // namespace

TEST_CASE("request는 Queued 상태와 경로를 만든다.") {
    AssetManager manager;
    const auto handle = manager.request("fixtures/gltf/triangle_indexed.gltf");

    REQUIRE(handle.valid());
    CHECK(std::string{manager.path(handle)} == "fixtures/gltf/triangle_indexed.gltf");

    const auto state = manager.state(handle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::Queued));

    CHECK(manager.resolve(handle) == nullptr);
    CHECK_FALSE(manager.error(handle).has_value());
}

TEST_CASE("요청은 Queued에서 Loading을 거쳐 CpuReady가 된다.") {
    AssetManager manager;
    const auto handle = manager.request("mesh.gltf");

    REQUIRE(manager.beginLoad(handle));

    auto state = manager.state(handle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::Loading));
    CHECK(manager.resolve(handle) == nullptr);
    CHECK_FALSE(manager.beginLoad(handle));

    REQUIRE(manager.complete(handle, makeMesh(1.0f)));

    state = manager.state(handle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::CpuReady));

    const CpuMesh* mesh = manager.resolve(handle);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->vertexCount() == 1u);
    CHECK(mesh->indexCount() == 1u);
    CHECK(mesh->indexed());
    CHECK(mesh->vertices[0].position[0] == doctest::Approx(1.0f));

    CHECK_FALSE(manager.beginLoad(handle));
}

TEST_CASE("Loading을 거치지 않은 완료는 거부한다.") {
    AssetManager manager;
    const auto handle = manager.request("mesh.gltf");

    CHECK_FALSE(manager.complete(handle, makeMesh(0.0f)));

    const auto state = manager.state(handle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::Queued));
}

TEST_CASE("실패는 Failed 상태와 오류를 남긴다.") {
    AssetManager manager;
    const auto handle = manager.request("bad.gltf");

    CHECK_FALSE(manager.fail(handle, GltfError::None));

    REQUIRE(manager.beginLoad(handle));
    REQUIRE(manager.fail(handle, GltfError::MalformedJson));

    const auto state = manager.state(handle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::Failed));

    const auto error = manager.error(handle);
    REQUIRE(error.has_value());
    CHECK(errorValue(*error) == errorValue(GltfError::MalformedJson));

    CHECK(manager.resolve(handle) == nullptr);
    CHECK_FALSE(manager.complete(handle, makeMesh(0.0f)));
}

TEST_CASE("unload는 핸들을 무효화하고 CPU 데이터 접근을 막는다.") {
    AssetManager manager;
    const auto handle = manager.request("mesh.gltf");

    REQUIRE(manager.beginLoad(handle));
    REQUIRE(manager.complete(handle, makeMesh(3.0f)));
    REQUIRE(manager.resolve(handle) != nullptr);

    REQUIRE(manager.unload(handle));

    CHECK(manager.resolve(handle) == nullptr);
    CHECK_FALSE(manager.state(handle).has_value());
    CHECK_FALSE(manager.error(handle).has_value());
    CHECK(manager.path(handle).empty());
    CHECK_FALSE(manager.unload(handle));
}

TEST_CASE("슬롯 재사용 뒤 이전 완료는 새 요청을 덮어쓰지 않는다.") {
    AssetManager manager;

    const auto oldHandle = manager.request("old.gltf");
    REQUIRE(manager.beginLoad(oldHandle));
    REQUIRE(manager.unload(oldHandle));

    const auto newHandle = manager.request("new.gltf");
    REQUIRE(newHandle.valid());
    CHECK(newHandle.index() == oldHandle.index());
    CHECK(newHandle.generation() != oldHandle.generation());

    auto state = manager.state(newHandle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::Queued));

    // 이전 요청의 늦은 완료·실패는 stale 핸들이므로 새 슬롯에 쓸 수 없다.
    CHECK_FALSE(manager.complete(oldHandle, makeMesh(1.0f)));
    CHECK_FALSE(manager.fail(oldHandle, GltfError::MalformedJson));

    state = manager.state(newHandle);
    REQUIRE(state.has_value());
    CHECK(stateValue(*state) == stateValue(AssetState::Queued));
    CHECK(manager.resolve(newHandle) == nullptr);

    REQUIRE(manager.beginLoad(newHandle));
    REQUIRE(manager.complete(newHandle, makeMesh(2.0f)));

    const CpuMesh* mesh = manager.resolve(newHandle);
    REQUIRE(mesh != nullptr);
    CHECK(mesh->vertices[0].position[0] == doctest::Approx(2.0f));
}

TEST_CASE("CpuReady 포인터는 다른 요청 추가로 무효화되지 않는다.") {
    AssetManager manager;

    const auto first = manager.request("first.gltf");
    REQUIRE(manager.beginLoad(first));
    REQUIRE(manager.complete(first, makeMesh(1.0f)));

    const CpuMesh* pointer = manager.resolve(first);
    REQUIRE(pointer != nullptr);

    for (int i = 0; i < 32; ++i) {
        const auto other = manager.request("other-" + std::to_string(i) + ".gltf");
        REQUIRE(manager.beginLoad(other));
        REQUIRE(manager.complete(other, makeMesh(2.0f)));
    }

    CHECK(manager.resolve(first) == pointer);
    CHECK(pointer->vertexCount() == 1u);
    CHECK(pointer->vertices[0].position[0] == doctest::Approx(1.0f));
}

TEST_CASE("stats는 요청·CPU 메시 보유량을 세고 unload 뒤 0으로 돌아간다.") {
    AssetManager manager;

    CHECK(manager.stats().liveRequests == 0);
    CHECK(manager.stats().cpuReady == 0);
    CHECK(manager.stats().cpuBytes == 0);

    const auto handle = manager.request("mesh.gltf");
    REQUIRE(handle.valid());
    CHECK(manager.stats().liveRequests == 1);
    CHECK(manager.stats().cpuReady == 0);

    REQUIRE(manager.beginLoad(handle));
    CHECK(manager.stats().liveRequests == 1);

    CpuMesh mesh = makeMesh(1.0f);
    const std::uint64_t expectedBytes = mesh.byteSize();
    CHECK(expectedBytes > 0);
    REQUIRE(manager.complete(handle, std::move(mesh)));

    CHECK(manager.stats().liveRequests == 1);
    CHECK(manager.stats().cpuReady == 1);
    CHECK(manager.stats().cpuBytes == expectedBytes);

    REQUIRE(manager.unload(handle));
    CHECK(manager.stats().liveRequests == 0);
    CHECK(manager.stats().cpuReady == 0);
    CHECK(manager.stats().cpuBytes == 0);
}

TEST_CASE("Failed 요청은 unload 전까지 live로 세고 CPU 바이트는 늘리지 않는다.") {
    AssetManager manager;

    const auto handle = manager.request("missing.gltf");
    REQUIRE(handle.valid());
    REQUIRE(manager.beginLoad(handle));
    REQUIRE(manager.fail(handle, GltfError::FileNotFound));

    CHECK(manager.stats().liveRequests == 1);
    CHECK(manager.stats().cpuReady == 0);
    CHECK(manager.stats().cpuBytes == 0);

    REQUIRE(manager.unload(handle));
    CHECK(manager.stats().liveRequests == 0);
}
