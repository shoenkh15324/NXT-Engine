#include "../dataset/dataset_fixture_manifest.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <doctest/doctest.h>
#include <filesystem>
#include <nxt/assets/loading/asset_manager.hpp>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <string>
#include <string_view>
#include <thread>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetState;
using nxt::assets::AsyncAssetLoader;
using nxt::assets::AsyncLoadConfig;
using nxt::assets::AsyncLoadFrameStats;
using nxt::assets::CpuDataset;
using nxt::assets::DatasetHandle;
using nxt::assets::dataset::DatasetErrorCode;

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
        total.datasetCompleted += stats.datasetCompleted;
        total.datasetFailed += stats.datasetFailed;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return total;
}

nxt::assets::dataset::DatasetParseResult makeDatasetResult() {
    nxt::assets::dataset::DatasetParseResult result;
    result.dataset.metadata.dims = {1u, 1u, 1u};
    result.dataset.metadata.scalarType = nxt::assets::dataset::DatasetScalarType::Float32;
    result.dataset.metadata.valueMin = 42.0f;
    result.dataset.metadata.valueMax = 42.0f;
    result.dataset.samples = {42.0f};
    result.readNs = 10;
    result.parseNs = 20;
    return result;
}

} // namespace

TEST_CASE("AsyncAssetLoader는 데이터셋을 worker에서 파싱하고 pump에서 반영한다") {
    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1});
    loader.start();

    const std::string path = (fixturesRoot() / "fixtures/dataset/scalar_3x2x2_uint16.raw").string();
    const DatasetHandle handle = loader.requestDataset(path);
    REQUIRE(handle.valid());
    CHECK(loader.inFlight() == 1);
    CHECK(loader.datasetInFlight() == 1);
    CHECK(manager.state<CpuDataset>(handle) == AssetState::Loading);

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    INFO("events=" << stats.events << " completed=" << stats.completed << " failed=" << stats.failed);
    CHECK(stats.events == 1);
    CHECK(stats.completed == 1);
    CHECK(stats.datasetCompleted == 1);
    CHECK(stats.datasetFailed == 0);
    CHECK(loader.inFlight() == 0);
    CHECK(loader.datasetInFlight() == 0);
    CHECK(manager.state<CpuDataset>(handle) == AssetState::CpuReady);

    const CpuDataset* dataset = manager.resolve<CpuDataset>(handle);
    REQUIRE(dataset != nullptr);
    CHECK(dataset->metadata.dims == std::array<std::uint32_t, 3>{3u, 2u, 2u});
    CHECK(static_cast<int>(dataset->metadata.scalarType) ==
          static_cast<int>(nxt::assets::dataset::DatasetScalarType::UInt16));
    CHECK(dataset->metadata.contentHash == 0x0c7a9c373860b6f7ULL);
    REQUIRE(dataset->samples.size() == 12u);
    CHECK(dataset->samples[11] == doctest::Approx(11.0f));

    const nxt::assets::AssetManagerStats assetStats = manager.stats();
    CHECK(assetStats.liveDatasetRequests == 1);
    CHECK(assetStats.cpuDatasets == 1);
    CHECK(assetStats.cpuDatasetBytes == 12u * sizeof(float));

    REQUIRE(manager.unload<CpuDataset>(handle));
    CHECK(manager.stats().liveDatasetRequests == 0);
    CHECK(manager.stats().cpuDatasets == 0);
    CHECK(manager.stats().cpuDatasetBytes == 0);

    loader.stop();
    loader.join();
}

TEST_CASE("데이터셋 parse 실패는 Failed 상태와 구조적 오류를 남긴다") {
    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1});
    loader.start();

    const std::string path = (fixturesRoot() / "fixtures/dataset/malformed_value.csv").string();
    const DatasetHandle handle = loader.requestDataset(path);
    REQUIRE(handle.valid());

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.events == 1);
    CHECK(stats.failed == 1);
    CHECK(stats.datasetFailed == 1);
    CHECK(stats.datasetCompleted == 0);
    CHECK(loader.datasetInFlight() == 0);
    CHECK(manager.state<CpuDataset>(handle) == AssetState::Failed);

    const std::optional<nxt::assets::dataset::DatasetError> error = manager.error<CpuDataset>(handle);
    REQUIRE(error.has_value());
    CHECK(static_cast<int>(error->code) == static_cast<int>(DatasetErrorCode::MalformedValue));
    CHECK(static_cast<int>(error->stage) == static_cast<int>(nxt::assets::dataset::DatasetStage::Parse));
    CHECK(error->recoverable());
    CHECK(manager.resolve<CpuDataset>(handle) == nullptr);
    CHECK(manager.stats().liveDatasetRequests == 1);
    CHECK(manager.stats().cpuDatasets == 0);
    CHECK(manager.stats().cpuDatasetBytes == 0);

    REQUIRE(manager.unload<CpuDataset>(handle));
    CHECK(manager.stats().liveDatasetRequests == 0);

    loader.stop();
    loader.join();
}

TEST_CASE("AsyncAssetLoader는 데이터셋 파싱을 기다리지 않고 pump에서 완료를 반영한다") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, {}, {},
                            [&release](std::string_view) {
                                while (!release.load(std::memory_order_acquire)) {
                                    std::this_thread::yield();
                                }
                                return makeDatasetResult();
                            });
    loader.start();

    const DatasetHandle handle = loader.requestDataset("slow.dataset");
    REQUIRE(handle.valid());
    CHECK(loader.inFlight() == 1);
    CHECK(manager.state<CpuDataset>(handle) == AssetState::Loading);

    const AsyncLoadFrameStats immediate = loader.pump();
    CHECK(immediate.events == 0);
    CHECK(immediate.completed == 0);
    CHECK(manager.state<CpuDataset>(handle) == AssetState::Loading);

    release.store(true, std::memory_order_release);
    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.datasetCompleted == 1);
    CHECK(manager.state<CpuDataset>(handle) == AssetState::CpuReady);
    REQUIRE(manager.resolve<CpuDataset>(handle) != nullptr);
    CHECK(manager.resolve<CpuDataset>(handle)->samples[0] == doctest::Approx(42.0f));

    loader.stop();
    loader.join();
}

TEST_CASE("데이터셋 in-flight 한도와 stale 완료를 지킨다") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncLoadConfig config;
    config.workerCount = 1;
    config.inFlightLimit = 1;

    AsyncAssetLoader loader(manager, config, {}, {},
                            [&release](std::string_view) {
                                while (!release.load(std::memory_order_acquire)) {
                                    std::this_thread::yield();
                                }
                                return makeDatasetResult();
                            });
    loader.start();

    const DatasetHandle first = loader.requestDataset("first.raw");
    REQUIRE(first.valid());
    CHECK_FALSE(loader.requestDataset("second.raw").valid());

    REQUIRE(manager.unload<CpuDataset>(first));
    release.store(true, std::memory_order_release);

    AsyncLoadFrameStats staleStats;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while ((staleStats.stale == 0) && (std::chrono::steady_clock::now() < deadline)) {
        staleStats = loader.pump();
        std::this_thread::yield();
    }
    CHECK(staleStats.stale == 1);
    CHECK(staleStats.datasetCompleted == 0);
    CHECK(staleStats.datasetFailed == 0);
    CHECK(loader.inFlight() == 0);
    CHECK_FALSE(manager.state<CpuDataset>(first).has_value());

    const DatasetHandle second = loader.requestDataset("second.raw");
    REQUIRE(second.valid());
    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.datasetCompleted == 1);
    CHECK(manager.state<CpuDataset>(second) == AssetState::CpuReady);

    REQUIRE(manager.unload<CpuDataset>(second));
    loader.stop();
    loader.join();
}

TEST_CASE("데이터셋 fixture의 성공·실패가 비동기 완료 경로에서 같은 코드로 보고된다") {
    using nxt::test::dataset::kFixtures;

    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1});
    loader.start();

    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name << " (" << fixture.path << ")");
        const std::string path = (fixturesRoot() / std::string{fixture.path}).string();
        const DatasetHandle handle = loader.requestDataset(path);
        REQUIRE(handle.valid());

        const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
        CHECK(stats.events == 1);

        if (fixture.expectedError == DatasetErrorCode::None) {
            CHECK(stats.datasetCompleted == 1);
            CHECK(stats.datasetFailed == 0);
            CHECK(manager.state<CpuDataset>(handle) == AssetState::CpuReady);
            REQUIRE(manager.resolve<CpuDataset>(handle) != nullptr);
            CHECK(manager.resolve<CpuDataset>(handle)->metadata.contentHash == fixture.fnv1a64);
        } else {
            CHECK(stats.datasetFailed == 1);
            CHECK(stats.datasetCompleted == 0);
            CHECK(manager.state<CpuDataset>(handle) == AssetState::Failed);
            const std::optional<nxt::assets::dataset::DatasetError> error = manager.error<CpuDataset>(handle);
            REQUIRE(error.has_value());
            CHECK(static_cast<int>(error->code) == static_cast<int>(fixture.expectedError));
        }

        REQUIRE(manager.unload<CpuDataset>(handle));
        CHECK(manager.stats().liveDatasetRequests == 0);
        CHECK(manager.stats().cpuDatasets == 0);
        CHECK(manager.stats().cpuDatasetBytes == 0);
    }

    loader.stop();
    loader.join();
}
