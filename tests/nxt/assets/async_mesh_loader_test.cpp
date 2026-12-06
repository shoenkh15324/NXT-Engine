#include <array>
#include <atomic>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/assets/asset_manager.hpp>
#include <nxt/assets/async_mesh_loader.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <string_view>
#include <thread>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetState;
using nxt::assets::AsyncLoadConfig;
using nxt::assets::AsyncLoadFrameStats;
using nxt::assets::AsyncMeshLoader;
using nxt::assets::MeshHandle;

nxt::assets::gltf::GltfLoadResult makeTriangleResult() {
    nxt::assets::gltf::GltfLoadResult result;
    result.mesh.vertices.resize(3);
    result.mesh.vertices[0].position = std::array<float, 3>{-0.5f, -0.5f, 0.0f};
    result.mesh.vertices[1].position = std::array<float, 3>{0.5f, -0.5f, 0.0f};
    result.mesh.vertices[2].position = std::array<float, 3>{0.0f, 0.5f, 0.0f};
    result.mesh.indices = {0u, 1u, 2u};
    result.mesh.bounds.min = std::array<float, 3>{-0.5f, -0.5f, 0.0f};
    result.mesh.bounds.max = std::array<float, 3>{0.5f, 0.5f, 0.0f};
    return result;
}

} // namespace

TEST_CASE("AsyncMeshLoader는 파싱을 기다리지 않고 pump에서 완료를 반영한다.") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncLoadConfig config;
    config.workerCount = 1;

    AsyncMeshLoader loader(manager, config, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeTriangleResult();
    });
    loader.start();

    const MeshHandle handle = loader.request("triangle.gltf");
    REQUIRE(handle.valid());
    CHECK(loader.inFlight() == 1);
    CHECK(manager.state(handle) == AssetState::Loading);

    // 파싱이 막혀 있어도 요청은 이미 반환했고 프레임은 계속 돈다.
    CHECK(loader.pump().completed == 0);
    CHECK(manager.state(handle) == AssetState::Loading);

    release.store(true, std::memory_order_release);

    AsyncLoadFrameStats stats;
    for (std::uint32_t spin = 0; (spin < 100000) && (stats.completed == 0); ++spin) {
        stats = loader.pump();
        std::this_thread::yield();
    }

    CHECK(stats.completed == 1);
    CHECK(loader.inFlight() == 0);
    CHECK(manager.state(handle) == AssetState::CpuReady);
    REQUIRE(manager.resolve(handle) != nullptr);
    CHECK(manager.resolve(handle)->indexCount() == 3);

    loader.stop();
    loader.join();
}

TEST_CASE("AsyncMeshLoader는 in-flight 한도를 지키고 언로드된 완료를 폐기한다.") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncLoadConfig config;
    config.workerCount = 1;
    config.inFlightLimit = 1;

    AsyncMeshLoader loader(manager, config, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeTriangleResult();
    });
    loader.start();

    const MeshHandle first = loader.request("first.gltf");
    REQUIRE(first.valid());
    CHECK_FALSE(loader.request("second.gltf").valid());

    // 완료 전에 해제해도 worker는 안전하게 끝나고 결과는 폐기된다.
    REQUIRE(manager.unload(first));

    release.store(true, std::memory_order_release);

    AsyncLoadFrameStats staleStats;
    for (std::uint32_t spin = 0; (spin < 100000) && (staleStats.stale == 0); ++spin) {
        staleStats = loader.pump();
        std::this_thread::yield();
    }
    CHECK(staleStats.stale == 1);
    CHECK(loader.inFlight() == 0);
    CHECK_FALSE(manager.state(first).has_value());

    const MeshHandle second = loader.request("second.gltf");
    REQUIRE(second.valid());

    AsyncLoadFrameStats completedStats;
    for (std::uint32_t spin = 0; (spin < 100000) && (completedStats.completed == 0); ++spin) {
        completedStats = loader.pump();
        std::this_thread::yield();
    }
    CHECK(completedStats.completed == 1);
    CHECK(manager.state(second) == AssetState::CpuReady);

    loader.stop();
    loader.join();
}