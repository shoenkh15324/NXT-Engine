#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <doctest/doctest.h>
#include <filesystem>
#include <nxt/assets/async_asset_loader.hpp>
#include <nxt/assets/gltf/gltf_texture.hpp>
#include <string>
#include <string_view>
#include <thread>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetState;
using nxt::assets::AsyncAssetLoader;
using nxt::assets::AsyncLoadConfig;
using nxt::assets::AsyncLoadFrameStats;
using nxt::assets::CpuImage;
using nxt::assets::CpuMesh;
using nxt::assets::MeshHandle;
using nxt::assets::TextureHandle;
using nxt::assets::texture::TextureError;

nxt::assets::gltf::GltfLoadResult makeMeshResult() {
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

nxt::assets::gltf::TextureLoadResult makeImageResult() {
    nxt::assets::gltf::TextureLoadResult result;
    result.image.width = 2;
    result.image.height = 2;
    result.image.format = nxt::assets::texture::TexturePixelFormat::Rgba8Srgb;
    result.image.pixels.assign(static_cast<std::size_t>(result.image.width) * result.image.height * 4u,
                               std::byte{0x80});
    result.samplerIndex = 0;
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
        total.meshCompleted += stats.meshCompleted;
        total.textureCompleted += stats.textureCompleted;
        total.meshFailed += stats.meshFailed;
        total.textureFailed += stats.textureFailed;
        total.textureUnreferenced += stats.textureUnreferenced;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return total;
}

} // namespace

TEST_CASE("AsyncAssetLoader는 텍스처 디코딩을 기다리지 않고 pump에서 완료를 반영한다.") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncLoadConfig config;
    config.workerCount = 1;

    AsyncAssetLoader loader(manager, config, {}, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeImageResult();
    });
    loader.start();

    const TextureHandle handle = loader.requestTexture("quad.gltf");
    REQUIRE(handle.valid());
    CHECK(loader.inFlight() == 1);
    CHECK(loader.textureInFlight() == 1);
    CHECK(manager.state<CpuImage>(handle) == AssetState::Loading);

    // 디코딩이 막혀 있어도 요청은 이미 반환했고 프레임은 계속 돈다.
    CHECK(loader.pump().textureCompleted == 0);
    CHECK(manager.state<CpuImage>(handle) == AssetState::Loading);

    release.store(true, std::memory_order_release);
    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);

    CHECK(stats.textureCompleted == 1);
    CHECK(loader.textureInFlight() == 0);
    CHECK(manager.state<CpuImage>(handle) == AssetState::CpuReady);
    REQUIRE(manager.resolve<CpuImage>(handle) != nullptr);
    CHECK(manager.resolve<CpuImage>(handle)->width == 2u);
    CHECK(manager.resolve<CpuImage>(handle)->height == 2u);

    REQUIRE(manager.unload<CpuImage>(handle));
    loader.stop();
    loader.join();
}

TEST_CASE("메시와 텍스처 요청이 서로를 굶기지 않고 함께 완료된다") {
    AssetManager manager;

    AsyncAssetLoader loader(
        manager, AsyncLoadConfig{.workerCount = 1}, [](std::string_view) { return makeMeshResult(); },
        [](std::string_view) { return makeImageResult(); });
    loader.start();

    const MeshHandle mesh = loader.requestMesh("mesh.gltf");
    const TextureHandle texture = loader.requestTexture("texture.gltf");
    REQUIRE(mesh.valid());
    REQUIRE(texture.valid());
    CHECK(loader.inFlight() == 2);

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.meshCompleted == 1);
    CHECK(stats.textureCompleted == 1);
    CHECK(manager.state<CpuMesh>(mesh) == AssetState::CpuReady);
    CHECK(manager.state<CpuImage>(texture) == AssetState::CpuReady);

    REQUIRE(manager.unload<CpuMesh>(mesh));
    REQUIRE(manager.unload<CpuImage>(texture));
    loader.stop();
    loader.join();
}

TEST_CASE("텍스처 한 요청의 실패는 다른 텍스처 요청을 건드리지 않는다") {
    AssetManager manager;

    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, {}, [](std::string_view path) {
        if (path == "bad.gltf") {
            nxt::assets::gltf::TextureLoadResult result;
            result.error = TextureError::MalformedImage;
            result.detail = "bad image";
            return result;
        }
        return makeImageResult();
    });
    loader.start();

    const TextureHandle good = loader.requestTexture("good.gltf");
    const TextureHandle bad = loader.requestTexture("bad.gltf");
    REQUIRE(good.valid());
    REQUIRE(bad.valid());

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.textureCompleted == 1);
    CHECK(stats.textureFailed == 1);

    CHECK(manager.state<CpuImage>(good) == AssetState::CpuReady);
    CHECK(manager.state<CpuImage>(bad) == AssetState::Failed);

    REQUIRE(manager.unload<CpuImage>(good));
    REQUIRE(manager.unload<CpuImage>(bad));
    loader.stop();
    loader.join();
}

TEST_CASE("언로드된 텍스처 완료는 stale로 폐기된다") {
    AssetManager manager;
    std::atomic<bool> release{false};

    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, {}, [&release](std::string_view) {
        while (!release.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        return makeImageResult();
    });
    loader.start();

    const TextureHandle handle = loader.requestTexture("stale.gltf");
    REQUIRE(handle.valid());
    REQUIRE(manager.unload<CpuImage>(handle));

    release.store(true, std::memory_order_release);
    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.stale == 1);
    CHECK(loader.textureInFlight() == 0);
    CHECK_FALSE(manager.state<CpuImage>(handle).has_value());

    loader.stop();
    loader.join();
}

TEST_CASE("실제 PNG fixture가 비동기 텍스처 경로에서 디코딩된다") {
    AssetManager manager;

    AsyncLoadConfig config;
    config.contentRoot = fixturesRoot();
    config.workerCount = 1;

    AsyncAssetLoader loader(manager, config);
    loader.start();

    const TextureHandle handle = loader.requestTexture("fixtures/texture/uv_quad.gltf");
    REQUIRE(handle.valid());

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.textureCompleted == 1);
    REQUIRE(manager.resolve<CpuImage>(handle) != nullptr);
    CHECK(manager.resolve<CpuImage>(handle)->width == 4u);
    CHECK(manager.resolve<CpuImage>(handle)->height == 2u);

    REQUIRE(manager.unload<CpuImage>(handle));
    loader.stop();
    loader.join();

    CHECK(manager.stats().liveTextureRequests == 0);
    CHECK(manager.stats().cpuImages == 0);
    CHECK(manager.stats().cpuImageBytes == 0);
}

TEST_CASE("baseColorTexture가 없는 텍스처는 failed가 아니라 unreferenced로 집계된다") {
    AssetManager manager;

    AsyncAssetLoader loader(manager, AsyncLoadConfig{.workerCount = 1}, {}, [](std::string_view) {
        nxt::assets::gltf::TextureLoadResult result;
        result.error = TextureError::NoTextureReference;
        result.detail = "no baseColorTexture";
        return result;
    });
    loader.start();

    const TextureHandle handle = loader.requestTexture("untextured.gltf");
    REQUIRE(handle.valid());

    const AsyncLoadFrameStats stats = pumpUntilIdle(loader);
    CHECK(stats.failed == 0);
    CHECK(stats.textureFailed == 0);
    CHECK(stats.textureUnreferenced == 1);
    CHECK(manager.state<CpuImage>(handle) == AssetState::Failed);

    REQUIRE(manager.unload<CpuImage>(handle));
    loader.stop();
    loader.join();
}
