#include "../gltf/gltf_fixture_manifest.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <doctest/doctest.h>
#include <filesystem>
#include <nxt/assets/loading/asset_manager.hpp>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <string>
#include <string_view>
#include <thread>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetState;
using nxt::assets::AsyncAssetLoader;
using nxt::assets::AsyncLoadConfig;
using nxt::assets::AsyncLoadFrameStats;
using nxt::assets::CpuMesh;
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

std::filesystem::path fixturesRoot() {
    return std::filesystem::path{NXT_FIXTURES_DIR};
}

/// @brief inFlight가 0이 될 때까지 pump한다. 테스트가 hang하지 않도록 상한을 둔다.
AsyncLoadFrameStats pumpUntilIdle(AsyncAssetLoader& loader) {
    AsyncLoadFrameStats total;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while ((loader.inFlight() != 0) && (std::chrono::steady_clock::now() < deadline)) {
        const AsyncLoadFrameStats stats = loader.pump();
        total.events += stats.events;
        total.completed += stats.completed;
        total.failed += stats.failed;
        total.stale += stats.stale;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return total;
}

} // namespace

TEST_CASE("AsyncAssetLoader는 파싱을 기다리지 않고 pump에서 완료를 반영한다.") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncLoadConfig config;
    config.workerCount = 1;

    AsyncAssetLoader loader(manager, config, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeTriangleResult();
    });
    loader.start();

    const MeshHandle handle = loader.requestMesh("triangle.gltf");
    REQUIRE(handle.valid());
    CHECK(loader.inFlight() == 1);
    CHECK(manager.state<CpuMesh>(handle) == AssetState::Loading);

    // 파싱이 막혀 있어도 요청은 이미 반환했고 프레임은 계속 돈다.
    CHECK(loader.pump().completed == 0);
    CHECK(manager.state<CpuMesh>(handle) == AssetState::Loading);

    release.store(true, std::memory_order_release);

    AsyncLoadFrameStats stats;
    for (std::uint32_t spin = 0; (spin < 100000) && (stats.completed == 0); ++spin) {
        stats = loader.pump();
        std::this_thread::yield();
    }

    CHECK(stats.completed == 1);
    CHECK(loader.inFlight() == 0);
    CHECK(manager.state<CpuMesh>(handle) == AssetState::CpuReady);
    REQUIRE(manager.resolve<CpuMesh>(handle) != nullptr);
    CHECK(manager.resolve<CpuMesh>(handle)->indexCount() == 3);

    loader.stop();
    loader.join();
}

TEST_CASE("AsyncAssetLoader는 in-flight 한도를 지키고 언로드된 완료를 폐기한다.") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncLoadConfig config;
    config.workerCount = 1;
    config.inFlightLimit = 1;

    AsyncAssetLoader loader(manager, config, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeTriangleResult();
    });
    loader.start();

    const MeshHandle first = loader.requestMesh("first.gltf");
    REQUIRE(first.valid());
    CHECK_FALSE(loader.requestMesh("second.gltf").valid());

    // 완료 전에 해제해도 worker는 안전하게 끝나고 결과는 폐기된다.
    REQUIRE(manager.unload<CpuMesh>(first));

    release.store(true, std::memory_order_release);

    AsyncLoadFrameStats staleStats;
    for (std::uint32_t spin = 0; (spin < 100000) && (staleStats.stale == 0); ++spin) {
        staleStats = loader.pump();
        std::this_thread::yield();
    }
    CHECK(staleStats.stale == 1);
    CHECK(loader.inFlight() == 0);
    CHECK_FALSE(manager.state<CpuMesh>(first).has_value());

    const MeshHandle second = loader.requestMesh("second.gltf");
    REQUIRE(second.valid());

    AsyncLoadFrameStats completedStats;
    for (std::uint32_t spin = 0; (spin < 100000) && (completedStats.completed == 0); ++spin) {
        completedStats = loader.pump();
        std::this_thread::yield();
    }
    CHECK(completedStats.completed == 1);
    CHECK(manager.state<CpuMesh>(second) == AssetState::CpuReady);

    loader.stop();
    loader.join();
}

TEST_CASE("실제 fixture의 오류가 비동기 완료 경로에서도 같은 코드로 보고된다") {
    using nxt::test::gltf::FixtureRole;
    using nxt::test::gltf::kFixtures;

    AssetManager manager;

    AsyncLoadConfig config;
    config.contentRoot = fixturesRoot();
    config.workerCount = 1;

    AsyncAssetLoader loader(manager, config);
    loader.start();

    for (const auto& fixture : kFixtures) {
        if (fixture.role != FixtureRole::Input) {
            continue;
        }

        INFO("fixture: " << fixture.name << " (" << fixture.path << ")");

        const MeshHandle handle = loader.requestMesh(std::string{fixture.path});
        REQUIRE(handle.valid());

        const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
        CHECK(stats.events == 1);

        if (fixture.expectedError == nxt::assets::gltf::GltfError::None) {
            CHECK(stats.completed == 1);
            CHECK(manager.state<CpuMesh>(handle) == AssetState::CpuReady);
            REQUIRE(manager.resolve<CpuMesh>(handle) != nullptr);
            CHECK(manager.resolve<CpuMesh>(handle)->vertexCount() > 0);
        } else {
            CHECK(stats.failed == 1);
            CHECK(manager.state<CpuMesh>(handle) == AssetState::Failed);
            REQUIRE(manager.error<CpuMesh>(handle).has_value());
            CHECK(static_cast<int>(*manager.error<CpuMesh>(handle)) == static_cast<int>(fixture.expectedError));
        }

        REQUIRE(manager.unload<CpuMesh>(handle));
    }

    loader.stop();
    loader.join();

    CHECK(manager.stats().liveRequests == 0);
    CHECK(manager.stats().cpuReady == 0);
    CHECK(manager.stats().cpuBytes == 0);
}

TEST_CASE("한 요청의 실패는 이미 준비된 다른 요청을 건드리지 않는다") {
    AssetManager manager;

    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, [](std::string_view path) {
        if (path == "bad.gltf") {
            nxt::assets::gltf::GltfLoadResult result;
            result.error = nxt::assets::gltf::GltfError::MalformedJson;
            result.detail = "bad json";
            return result;
        }
        return makeTriangleResult();
    });
    loader.start();

    const MeshHandle good = loader.requestMesh("good.gltf");
    const MeshHandle bad = loader.requestMesh("bad.gltf");
    REQUIRE(good.valid());
    REQUIRE(bad.valid());

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.completed == 1);
    CHECK(stats.failed == 1);

    CHECK(manager.state<CpuMesh>(good) == AssetState::CpuReady);
    REQUIRE(manager.resolve<CpuMesh>(good) != nullptr);
    CHECK(manager.state<CpuMesh>(bad) == AssetState::Failed);

    loader.stop();
    loader.join();
}

TEST_CASE("종료 중 미완료 로딩은 결과를 반영하지 않고 소유권을 정리한다") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeTriangleResult();
    });
    loader.start();

    const MeshHandle handle = loader.requestMesh("slow.gltf");
    REQUIRE(handle.valid());
    CHECK(loader.inFlight() == 1);

    loader.stop();
    CHECK_FALSE(loader.accepting());
    CHECK_FALSE(loader.requestMesh("late.gltf").valid());

    release.store(true, std::memory_order_release);
    loader.join();

    // join()은 남은 결과를 버리므로 요청은 Loading에 머문다.
    CHECK(loader.inFlight() == 0);
    CHECK_FALSE(loader.running());
    CHECK(manager.state<CpuMesh>(handle) == AssetState::Loading);
    CHECK(manager.resolve<CpuMesh>(handle) == nullptr);

    REQUIRE(manager.unload<CpuMesh>(handle));
    CHECK(manager.stats().liveRequests == 0);
    CHECK(manager.stats().cpuBytes == 0);
}

TEST_CASE("로딩 중 소멸자로 끝나도 hang 없이 worker와 결과를 정리한다") {
    AssetManager manager;
    MeshHandle handle;

    {
        AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, [](std::string_view) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            return makeTriangleResult();
        });
        loader.start();
        handle = loader.requestMesh("slow.gltf");
        REQUIRE(handle.valid());
    }

    // 소멸자가 stop/join한 뒤이므로 결과는 반영되지 않았고, 요청은 남아 있다.
    CHECK(manager.state<CpuMesh>(handle) == AssetState::Loading);
    REQUIRE(manager.unload<CpuMesh>(handle));
    CHECK(manager.stats().liveRequests == 0);
    CHECK(manager.stats().cpuBytes == 0);
}
