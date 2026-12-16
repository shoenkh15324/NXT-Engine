#include <cstddef>
#include <doctest/doctest.h>
#include <fstream>
#include <iterator>
#include <nxt/assets/loading/asset_manager.hpp>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/engine/scene/scene_proxy_bridge.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/world/scene_proxy.hpp>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>

namespace {

namespace assets = nxt::assets;
namespace engine = nxt::engine;
namespace math = nxt::math;
namespace renderer = nxt::renderer;

/**
 * @brief 저장소 기준 상대 경로의 소스를 읽는다.
 *
 * @param[in] relativePath 프로젝트 루트 기준 경로.
 * @return 파일 전체 내용.
 */
[[nodiscard]]
std::string readSource(const char* relativePath) {
    const std::string path = std::string{NXT_SOURCE_DIR} + "/" + relativePath;
    std::ifstream file{path};
    REQUIRE_MESSAGE(file.is_open(), "source not found: ", path);
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

/// @brief 소스에 engine 헤더 include가 있는지 찾는다.
[[nodiscard]]
bool includesEngineHeader(const std::string& source) {
    return source.find("#include <nxt/engine") != std::string::npos;
}

} // namespace

TEST_CASE("Scene은 추가 순서를 유지하고 개수를 센다.") {
    engine::Scene scene;

    scene.add(engine::SceneObject{.color = {1.0f, 0.0f, 0.0f}});
    scene.add(engine::SceneObject{.color = {0.0f, 1.0f, 0.0f}});
    scene.add(engine::SceneObject{.color = {0.0f, 0.0f, 1.0f}});

    REQUIRE(scene.objectCount() == 3);
    const std::span<const engine::SceneObject> objects = scene.objects();
    REQUIRE(objects.size() == 3);

    CHECK(objects[0].color.x == doctest::Approx(1.0f));
    CHECK(objects[1].color.y == doctest::Approx(1.0f));
    CHECK(objects[2].color.z == doctest::Approx(1.0f));
}

TEST_CASE("논리 씬 물체는 assets CPU 핸들만 보관한다.") {
    static_assert(std::is_same_v<decltype(std::declval<engine::SceneObject>().mesh), assets::MeshHandle>);
    static_assert(std::is_same_v<decltype(std::declval<engine::SceneObject>().texture), assets::TextureHandle>);

    static_assert(!std::is_same_v<decltype(std::declval<engine::SceneObject>().mesh), renderer::MeshHandle>);
    static_assert(!std::is_same_v<decltype(std::declval<engine::SceneObject>().texture), renderer::TextureHandle>);

    engine::SceneObject object{
        .mesh = assets::MeshHandle::make(3, 1),
        .texture = assets::TextureHandle::make(4, 2),
    };
    CHECK(object.mesh.valid());
    CHECK(object.texture.valid());
}

TEST_CASE("makeSceneProxy는 변환·경계·재질·핸들을 그대로 복사한다.") {
    const engine::SceneObject object{
        .color = {0.10f, 0.20f, 0.30f},
        .space = engine::SceneSpace::World,
    };
    const math::Mat4 transform = math::translation(math::Vec3{1.0f, 2.0f, 3.0f}) * math::scale(2.0f);
    const math::Aabb bounds{.min = {-1.0f, -2.0f, -3.0f}, .max = {4.0f, 5.0f, 6.0f}};
    const renderer::MeshHandle mesh = renderer::MeshHandle::make(7, 1);
    const renderer::TextureHandle texture = renderer::TextureHandle::make(8, 2);
    const engine::MaterialSnapshot material{
        .baseColor = {0.10f, 0.20f, 0.30f}, .texture = texture, .metallic = 0.25f, .roughness = 0.75f};

    const renderer::SceneProxy proxy = engine::makeSceneProxy(object, transform, bounds, mesh, material);

    for (std::size_t index = 0; index < 16; ++index) {
        CHECK(proxy.model.data()[index] == doctest::Approx(transform.data()[index]));
    }

    CHECK(proxy.bounds.min.x == doctest::Approx(-1.0f));
    CHECK(proxy.bounds.min.y == doctest::Approx(-2.0f));
    CHECK(proxy.bounds.min.z == doctest::Approx(-3.0f));
    CHECK(proxy.bounds.max.x == doctest::Approx(4.0f));
    CHECK(proxy.bounds.max.y == doctest::Approx(5.0f));
    CHECK(proxy.bounds.max.z == doctest::Approx(6.0f));

    CHECK(proxy.color.x == doctest::Approx(0.10f));
    CHECK(proxy.color.y == doctest::Approx(0.20f));
    CHECK(proxy.color.z == doctest::Approx(0.30f));
    CHECK(proxy.mesh == mesh);
    CHECK(proxy.texture == texture);
    CHECK(proxy.metallic == doctest::Approx(0.25f));
    CHECK(proxy.roughness == doctest::Approx(0.75f));
    CHECK(proxy.space == renderer::ObjectSpace::World);
}

TEST_CASE("같은 메시에 재질이 다르면 프록시의 색·텍스처가 달라진다.") {
    const engine::SceneObject object{.space = engine::SceneSpace::World};
    const renderer::MeshHandle mesh = renderer::MeshHandle::make(7, 1);

    const engine::MaterialSnapshot first{.baseColor = {1.0f, 0.0f, 0.0f}, .texture = renderer::TextureHandle{}};
    const renderer::TextureHandle secondTexture = renderer::TextureHandle::make(9, 1);
    const engine::MaterialSnapshot second{.baseColor = {0.0f, 0.0f, 1.0f}, .texture = secondTexture};

    const renderer::SceneProxy firstProxy =
        engine::makeSceneProxy(object, math::Mat4::identity(), math::Aabb{}, mesh, first);
    const renderer::SceneProxy secondProxy =
        engine::makeSceneProxy(object, math::Mat4::identity(), math::Aabb{}, mesh, second);

    CHECK(firstProxy.mesh == secondProxy.mesh);
    CHECK(firstProxy.color.x == doctest::Approx(1.0f));
    CHECK(secondProxy.color.x == doctest::Approx(0.0f));
    CHECK(firstProxy.color.z == doctest::Approx(0.0f));
    CHECK(secondProxy.color.z == doctest::Approx(1.0f));
    CHECK(firstProxy.texture != secondProxy.texture);
    CHECK_FALSE(firstProxy.texture.valid());
    CHECK(secondProxy.texture == secondTexture);
}

TEST_CASE("makeSceneProxy는 clip 공간을 renderer 좌표 공간으로 옮긴다.") {
    const engine::SceneObject object{.space = engine::SceneSpace::Clip};
    const math::Mat4 transform = math::Mat4::identity();
    const math::Aabb bounds{};

    const renderer::SceneProxy proxy =
        engine::makeSceneProxy(object, transform, bounds, renderer::MeshHandle{}, engine::MaterialSnapshot{});

    CHECK(proxy.space == renderer::ObjectSpace::Clip);
    CHECK_FALSE(proxy.mesh.valid());
    CHECK_FALSE(proxy.texture.valid());
}

TEST_CASE("renderer 월드 헤더와 구현은 engine 헤더를 포함하지 않는다.") {
    for (const char* path : {
             "src/nxt/renderer/world/scene_proxy.hpp",
             "src/nxt/renderer/world/world.hpp",
             "src/nxt/renderer/world/world.cpp",
         }) {
        CAPTURE(path);
        CHECK_FALSE(includesEngineHeader(readSource(path)));
    }
}

TEST_CASE("Scene은 소유 메시·텍스처 핸들을 등록하고 추적한다.") {
    engine::Scene scene;

    const assets::MeshHandle mesh1 = assets::MeshHandle::make(1, 1);
    const assets::MeshHandle mesh2 = assets::MeshHandle::make(2, 1);
    const assets::TextureHandle texture1 = assets::TextureHandle::make(3, 1);

    scene.registerOwnedMesh(mesh1);
    scene.registerOwnedMesh(mesh2);
    scene.registerOwnedTexture(texture1);

    const std::span<const assets::MeshHandle> ownedMeshes = scene.ownedMeshes();
    REQUIRE(ownedMeshes.size() == 2);
    CHECK(ownedMeshes[0] == mesh1);
    CHECK(ownedMeshes[1] == mesh2);

    const std::span<const assets::TextureHandle> ownedTextures = scene.ownedTextures();
    REQUIRE(ownedTextures.size() == 1);
    CHECK(ownedTextures[0] == texture1);
}

TEST_CASE("clear()는 모든 물체와 소유 핸들을 비운다.") {
    engine::Scene scene;

    scene.add(engine::SceneObject{.color = {1.0f, 0.0f, 0.0f}});
    scene.registerOwnedMesh(assets::MeshHandle::make(1, 1));
    scene.registerOwnedTexture(assets::TextureHandle::make(2, 1));

    REQUIRE(scene.objectCount() == 1);
    REQUIRE(scene.ownedMeshes().size() == 1);
    REQUIRE(scene.ownedTextures().size() == 1);

    scene.clear();

    CHECK(scene.objectCount() == 0);
    CHECK(scene.ownedMeshes().empty());
    CHECK(scene.ownedTextures().empty());
}

TEST_CASE("씬 전환 후 이전 세대의 완료는 stale로 폐기된다.") {
    using namespace nxt::assets;

    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{
                                         .contentRoot = std::filesystem::path{NXT_SOURCE_DIR} / "tests/fixtures",
                                         .workerCount = 1,
                                         .jobQueueCapacity = 16,
                                         .inFlightLimit = 4,
                                         .eventCapacity = 16,
                                     });
    loader.start();

    // 세대 1로 요청
    loader.setCurrentSceneGeneration(1);
    const auto handle1 = loader.requestMesh("gltf/triangle_indexed.gltf", 1);
    REQUIRE(handle1.valid());

    // pump 전에 세대를 2로 전환 → 세대 1 완료는 stale로 폐기되어야 한다.
    // 완료 이벤트는 pump에서만 소비되므로 currentSceneGeneration_이 2로 고정된 상태로 처리된다.
    loader.setCurrentSceneGeneration(2);

    bool sawStale = false;
    for (int i = 0; i < 500 && !sawStale; ++i) {
        const auto stats = loader.pump();
        if (stats.stale > 0) {
            sawStale = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    // 세대 1 완료는 stale, meshCompleted는 0이어야 한다.
    CHECK(sawStale);
    CHECK(loader.pump().meshCompleted == 0);

    loader.stop();
    loader.join();
}

TEST_CASE("A→B→C 연속 전환 시 최신 세대 C만 완료된다.") {
    using namespace nxt::assets;

    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{
                                         .contentRoot = std::filesystem::path{NXT_SOURCE_DIR} / "tests/fixtures",
                                         .workerCount = 1,
                                         .jobQueueCapacity = 16,
                                         .inFlightLimit = 4,
                                         .eventCapacity = 16,
                                     });
    loader.start();

    // 세대를 올리며 A, B, C 요청. 마지막 currentSceneGeneration_은 3.
    loader.setCurrentSceneGeneration(1);
    const auto handleA = loader.requestMesh("gltf/triangle_indexed.gltf", 1);
    REQUIRE(handleA.valid());

    loader.setCurrentSceneGeneration(2);
    const auto handleB = loader.requestMesh("gltf/triangle_indexed.gltf", 2);
    REQUIRE(handleB.valid());

    loader.setCurrentSceneGeneration(3);
    const auto handleC = loader.requestMesh("gltf/triangle_indexed.gltf", 3);
    REQUIRE(handleC.valid());

    // pump: A(gen1), B(gen2)는 stale, C(gen3)만 완료.
    int completed = 0;
    int stale = 0;
    for (int i = 0; i < 1000 && completed < 1; ++i) {
        const auto stats = loader.pump();
        completed += static_cast<int>(stats.meshCompleted);
        stale += static_cast<int>(stats.stale);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    // 최신 세대 C만 완료되고, A·B는 stale로 폐기된다.
    CHECK(completed == 1);
    CHECK(stale == 2);

    loader.stop();
    loader.join();
}

TEST_CASE("실패 완료는 stale이 아니라 failed로 집계된다.") {
    using namespace nxt::assets;

    AssetManager manager;
    AsyncAssetLoader loader(manager, AsyncLoadConfig{
                                         .contentRoot = std::filesystem::path{NXT_SOURCE_DIR} / "tests/fixtures",
                                         .workerCount = 1,
                                         .jobQueueCapacity = 16,
                                         .inFlightLimit = 4,
                                         .eventCapacity = 16,
                                     });
    loader.start();

    // 현재 세대와 요청 세대를 일치시켜 stale이 아닌 failed로 처리되게 한다.
    loader.setCurrentSceneGeneration(1);
    const auto handle = loader.requestMesh("gltf/nonexistent.gltf", 1);
    REQUIRE(handle.valid());

    bool failed = false;
    for (int i = 0; i < 500 && !failed; ++i) {
        const auto stats = loader.pump();
        if (stats.meshFailed > 0) {
            failed = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(failed);

    loader.stop();
    loader.join();
}
