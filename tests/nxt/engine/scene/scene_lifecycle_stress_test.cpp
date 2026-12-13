#include <chrono>
#include <cstdint>
#include <doctest/doctest.h>
#include <filesystem>
#include <nxt/assets/loading/asset_manager.hpp>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <nxt/assets/types/cpu_image.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <thread>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetManagerStats;
using nxt::assets::AssetState;
using nxt::assets::AsyncAssetLoader;
using nxt::assets::AsyncLoadConfig;
using nxt::assets::CpuImage;
using nxt::assets::CpuMesh;

/// @brief 테스트 fixture 기준 디렉터리이다. 저장소의 tests/ 아래를 그대로 쓴다.
[[nodiscard]]
std::filesystem::path fixturesRoot() {
    return std::filesystem::path{NXT_SOURCE_DIR} / "tests/fixtures";
}

/// @brief 한 사이클에서 소비한 완료 통계의 합이다.
struct PumpTotals {
    std::uint64_t events{0};
    std::uint64_t completed{0};
    std::uint64_t failed{0};
    std::uint64_t stale{0};
    std::uint64_t meshCompleted{0};
    std::uint64_t textureCompleted{0};
    std::uint64_t meshFailed{0};
};

/// @brief inFlight가 0이 될 때까지 pump한다. 실패 시 hang하지 않도록 상한을 둔다.
[[nodiscard]]
PumpTotals pumpUntilIdle(AsyncAssetLoader& loader) {
    PumpTotals totals;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while ((loader.inFlight() != 0) && (std::chrono::steady_clock::now() < deadline)) {
        const auto stats = loader.pump();
        totals.events += stats.events;
        totals.completed += stats.completed;
        totals.failed += stats.failed;
        totals.stale += stats.stale;
        totals.meshCompleted += stats.meshCompleted;
        totals.textureCompleted += stats.textureCompleted;
        totals.meshFailed += stats.meshFailed;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return totals;
}

[[nodiscard]]
bool allCpuResourcesReleased(const AssetManagerStats& stats) noexcept {
    return (stats.liveRequests == 0) && (stats.cpuReady == 0) && (stats.cpuBytes == 0) &&
           (stats.liveTextureRequests == 0) && (stats.cpuImages == 0) && (stats.cpuImageBytes == 0);
}

} // namespace

TEST_CASE("100회 로딩·언로드 사이클에서 CPU 자산과 요청이 누적되지 않는다.") {
    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{.contentRoot = fixturesRoot(), .workerCount = 1});
    loader.start();

    for (std::uint32_t cycle = 0; cycle < 100; ++cycle) {
        const std::uint32_t generation = cycle + 1;
        loader.setCurrentSceneGeneration(generation);

        const auto mesh = loader.requestMesh("gltf/triangle_indexed.gltf", generation);
        const auto corrupt = loader.requestMesh("gltf/corrupt_json.gltf", generation);
        const auto texture = loader.requestTexture("texture/uv_quad.gltf", generation);

        REQUIRE(mesh.valid());
        REQUIRE(corrupt.valid());
        REQUIRE(texture.valid());

        const PumpTotals totals = pumpUntilIdle(loader);
        CHECK(loader.inFlight() == 0);
        CHECK(totals.meshCompleted == 1);
        CHECK(totals.meshFailed == 1);
        CHECK(totals.textureCompleted == 1);

        // 씬 언로드와 같은 순서로 CPU 소유권을 해제한다.
        CHECK(manager.unload<CpuMesh>(mesh));
        CHECK(manager.unload<CpuMesh>(corrupt));
        CHECK(manager.unload<CpuImage>(texture));

        const AssetManagerStats stats = manager.stats();
        CHECK(allCpuResourcesReleased(stats));
    }

    loader.stop();
    loader.join();

    const AssetManagerStats finalStats = manager.stats();
    CHECK(allCpuResourcesReleased(finalStats));
}

TEST_CASE("로딩·준비·stale 각 단계에서 종료를 주입해도 요청이 남지 않는다.") {
    for (int phase = 0; phase < 3; ++phase) {
        AssetManager manager;
        nxt::assets::MeshHandle mesh;
        nxt::assets::TextureHandle texture;

        {
            AsyncAssetLoader loader(manager, AsyncLoadConfig{.contentRoot = fixturesRoot(), .workerCount = 1});
            loader.start();
            loader.setCurrentSceneGeneration(1);

            mesh = loader.requestMesh("gltf/triangle_indexed.gltf", 1);
            texture = loader.requestTexture("texture/uv_quad.gltf", 1);
            REQUIRE(mesh.valid());
            REQUIRE(texture.valid());

            if (phase == 1) {
                // 업로드 직전: CPU 결과가 준비된 상태에서 종료한다.
                const PumpTotals totals = pumpUntilIdle(loader);
                CHECK(totals.meshCompleted == 1);
                CHECK(totals.textureCompleted == 1);
                CHECK(manager.state<CpuMesh>(mesh) == AssetState::CpuReady);
                CHECK(manager.state<CpuImage>(texture) == AssetState::CpuReady);
            } else if (phase == 2) {
                // 로딩 중 씬 세대가 바뀐 경우: 완료는 stale로 폐기된다.
                loader.setCurrentSceneGeneration(2);
                const PumpTotals totals = pumpUntilIdle(loader);
                CHECK(totals.completed == 0);
                CHECK(totals.stale == 2);
            }

            loader.stop();
            loader.join();
        }

        // Engine::shutdown()/unloadScene()이 하던 정리를 그대로 재현한다.
        (void)manager.unload<CpuMesh>(mesh);
        (void)manager.unload<CpuImage>(texture);

        const AssetManagerStats stats = manager.stats();
        CHECK(allCpuResourcesReleased(stats));
    }
}
