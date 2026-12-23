#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_material.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/transform.hpp>
#include <nxt/renderer/mesh/mesh.hpp>
#include <span>
#include <utility>
#include <vector>

namespace nxt::sandbox {

namespace {

namespace assets = ::nxt::assets;
namespace math = ::nxt::math;

/// @brief 단위 삼각형의 clip 공간 경계이다.
constexpr math::Aabb kUnitTriangleBounds{
    .min = {-0.5f, -0.5f, 0.0f},
    .max = {0.5f, 0.5f, 0.0f},
};

/**
 * @brief 기본 데모에서 보여 줄 오브젝트 배치 하나이다.
 *
 * meshPath는 content 기준 경로이고, texturePath는 base color 텍스처 glTF 경로이다.
 * metallic·roughness는 재질 핸들을 만들어 셰이더 4-B3 경로에 넘긴다.
 */
struct DemoPlacement {
    const char* name;
    const char* meshPath;
    const char* texturePath;
    math::Vec3 position;
    math::Vec3 rotationRadians;
    float scale;
    float metallic;
    float roughness;
};

/// @brief 기본 실행에서 쓰는 3D 데모 씬이다.
///
/// 경로는 content/ 기준이다. 금속 구·나무 상자·라디오·아보카도를 배치해
/// 재질의 metallic·roughness 차이와 조명 방향을 눈으로 확인할 수 있게 한다.
constexpr DemoPlacement kDemoPlacements[] = {
    {"wood crate",
     "mesh/wood_cube.gltf",
     "texture/wood_planks.gltf",
     {-2.1f, 0.5f, 0.15f},
     {0.0f, 0.35f, 0.0f},
     0.9f,
     0.0f,
     0.72f},
    {"metal sphere",
     "mesh/metal_sphere.gltf",
     "texture/metal_plate.gltf",
     {-0.75f, 0.55f, -0.15f},
     {0.0f, 0.5f, 0.0f},
     1.0f,
     1.0f,
     0.22f},
    {"boombox",
     "mesh/boombox.gltf",
     "texture/boombox.gltf",
     {0.75f, 0.55f, 0.0f},
     {0.0f, -0.25f, 0.0f},
     48.0f,
     0.35f,
     0.45f},
    {"avocado",
     "mesh/avocado.gltf",
     "texture/avocado.gltf",
     {2.15f, 0.08f, 0.1f},
     {0.0f, 0.3f, 0.0f},
     12.0f,
     0.0f,
     0.55f},
};

/// @brief 4-B4 측정 데모에서 오브젝트별로 쓰는 배치 값이다.
struct DemoLayout {
    math::Vec3 position;
    math::Vec3 rotationRadians;
    float scale;
};

/**
 * @brief 오브젝트 인덱스에 맞는 데모 배치를 반환한다.
 *
 * 첫 4개는 기본 데모 배치를 그대로 쓴다. 4개가 넘으면 같은 콘텐츠를 뒤쪽
 * 행에 축소·상승 배치해 재질 수와 무관하게 같은 오브젝트 구성을 유지한다.
 */
[[nodiscard]]
DemoLayout demoLayoutAt(std::size_t objectIndex) noexcept {
    const DemoPlacement& base = kDemoPlacements[objectIndex % std::size(kDemoPlacements)];
    const std::size_t cycle = objectIndex / std::size(kDemoPlacements);
    if (cycle == 0) {
        return {.position = base.position, .rotationRadians = base.rotationRadians, .scale = base.scale};
    }

    const float row = static_cast<float>(cycle);
    const float scaleFactor = std::pow(0.7f, row);
    return {
        .position = {base.position.x * 0.55f, base.position.y + (0.45f * row), base.position.z - (1.45f * row)},
        .rotationRadians = base.rotationRadians,
        .scale = base.scale * scaleFactor,
    };
}

/**
 * @brief 메시 인덱스별 고정 배치이다.
 *
 * 0번은 왼쪽·가까이, 1번은 오른쪽·멀리에 두어 깊이 차이를 보이게 한다.
 * 2번부터는 화면 밖에 두어 컬링 on/off의 화면 결과가 같은지 확인한다.
 */
[[nodiscard]]
math::Vec3 meshPosition(std::size_t index) noexcept {
    if (index == 0) {
        return {-0.5f, 0.75f, -2.0f};
    }
    if (index == 1) {
        return {0.2f, 0.75f, -3.5f};
    }
    return {20.0f + static_cast<float>(index), 0.75f, -2.0f};
}

/// @brief 메시 인덱스별 색이다.
[[nodiscard]]
math::Vec3 meshColor(std::size_t index) noexcept {
    constexpr math::Vec3 kColors[] = {
        {1.0f, 0.55f, 0.15f},
        {0.20f, 0.80f, 1.00f},
        {0.80f, 0.40f, 1.00f},
    };
    return kColors[index % 3u];
}

[[nodiscard]]
assets::TextureHandle requestTexture(engine::Engine& engine, const char* path, assets::AssetOwnership ownership) {
    if (path == nullptr) {
        return {};
    }

    const assets::TextureHandle texture = engine.requestTexture(path, ownership);
    if (!texture.valid()) {
        // 요청 거부는 즉시 알 수 있지만, 실제 디코딩·업로드 실패는 엔진이
        // 비동기 완료 시점에 로그를 남기고 예약 핸들을 파괴한다.
        NXT_LOG_WARN(Assets, Loaders, "texture request rejected, using base color factor: path={}", path);
    }
    return texture;
}

bool addDemoFloor(engine::Engine& engine);

} // namespace

std::size_t demoObjectCount(std::uint32_t materialCount) noexcept {
    if (materialCount == 0) {
        return kDefaultDemoObjectCount;
    }
    return std::max<std::size_t>(materialCount, kDemoMaterialSceneObjects);
}

std::size_t demoMaterialCount(std::uint32_t materialCount) noexcept {
    return (materialCount == 0) ? kDefaultDemoMaterialCount : materialCount;
}

bool buildDemoWorld(engine::Engine& engine, assets::AssetOwnership ownership, std::uint32_t materialCount) {
    if (materialCount == 0) {
        struct DemoMaterial {
            assets::TextureHandle texture;
            assets::MaterialHandle material;
        };
        std::array<DemoMaterial, std::size(kDemoPlacements)> materials{};
        std::size_t textured = 0;
        for (std::size_t index = 0; index < std::size(kDemoPlacements); ++index) {
            const DemoPlacement& placement = kDemoPlacements[index];
            const assets::TextureHandle texture = requestTexture(engine, placement.texturePath, ownership);
            if (texture.valid()) {
                ++textured;
            }
            materials[index] = DemoMaterial{
                .texture = texture,
                .material =
                    engine.createMaterial(assets::MaterialDesc{
                        .name = placement.name,
                        .baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f},
                        .metallic = placement.metallic,
                        .roughness = placement.roughness,
                        .baseColorTexture = texture,
                    }),
            };
        }

        const std::size_t objectCount = demoObjectCount(0);
        for (std::size_t objectIndex = 0; objectIndex < objectCount; ++objectIndex) {
            const std::size_t placementIndex = objectIndex % std::size(kDemoPlacements);
            const DemoPlacement& placement = kDemoPlacements[placementIndex];
            const DemoLayout layout = demoLayoutAt(objectIndex);
            const math::Transform placementTransform{
                .translation = layout.position,
                .rotationRadians = layout.rotationRadians,
                .scale = math::Vec3{layout.scale},
            };
            const assets::MeshHandle handle =
                engine.requestMesh(placement.meshPath,
                                   engine::SceneObject{
                                       .transform = placementTransform.matrix(),
                                       .color = {1.0f, 1.0f, 1.0f},
                                       .texture = materials[placementIndex].texture,
                                       .material = materials[placementIndex].material,
                                       .space = engine::SceneSpace::World,
                                   },
                                   ownership);
            if (!handle.valid()) {
                NXT_LOG_ERROR(Assets, Loaders, "demo mesh request rejected: path={}", placement.meshPath);
                return false;
            }
        }

        if (!addDemoFloor(engine)) {
            return false;
        }

        NXT_LOG_INFO(Assets, Loaders, "demo scene requested: meshes={} objects={} textures={} materials={}", objectCount,
                     objectCount + 1u, textured, kDefaultDemoMaterialCount);
        return true;
    }

    // 4-B4: 재질 N개를 만들 때 같은 텍스처 경로는 한 번만 요청하고 CPU 핸들을
    // 공유한다. 재질 수가 늘어도 텍스처 업로드·descriptor 갱신이 N에 비례하지 않는다.
    struct CachedTexture {
        const char* path;
        assets::TextureHandle handle;
    };
    std::vector<CachedTexture> textures;
    const auto textureFor = [&](const char* path) {
        for (const CachedTexture& cached : textures) {
            if (cached.path == path) {
                return cached.handle;
            }
        }
        const assets::TextureHandle handle = requestTexture(engine, path, ownership);
        textures.push_back(CachedTexture{.path = path, .handle = handle});
        return handle;
    };

    std::vector<assets::MaterialHandle> materials;
    materials.reserve(materialCount);
    for (std::uint32_t materialIndex = 0; materialIndex < materialCount; ++materialIndex) {
        const DemoPlacement& source = kDemoPlacements[materialIndex % std::size(kDemoPlacements)];
        const assets::TextureHandle texture = textureFor(source.texturePath);
        // 5-A4: 재질 8/64가 같은 4개 텍스처를 써도 서로 다른 재질 키가 되도록
        // 4개 묶음마다 roughness를 조금씩 올린다. 같은 인덱스의 재질 수 조합은
        // 동일 값을 쓰므로 bindless on/off 비교 조건은 같다.
        // fallback 슬롯 1개 + 사용자 슬롯 63개에 64번째 재질까지 맞추기 위해
        // 마지막 재질은 같은 source의 직전 cycle과 재질 키를 공유한다.
        std::uint32_t cycleIndex = materialIndex / static_cast<std::uint32_t>(std::size(kDemoPlacements));
        if ((materialIndex == renderer::kBindlessMaterialCapacity - 1u) && (cycleIndex > 0u)) {
            --cycleIndex;
        }
        const float cycleOffset = 0.002f * static_cast<float>(cycleIndex);
        const float roughness = std::clamp(source.roughness + cycleOffset, 0.04f, 1.0f);
        const assets::MaterialHandle material =
            engine.createMaterial(assets::MaterialDesc{
                .name = std::format("{} #{}", source.name, materialIndex + 1u),
                .baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f},
                .metallic = source.metallic,
                .roughness = roughness,
                .baseColorTexture = texture,
            });
        if (!material.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "demo material rejected: index={}", materialIndex);
            return false;
        }
        materials.push_back(material);
    }

    // 5-A4: 재질 1/8/64 비교는 같은 64개 오브젝트 배치를 쓴다. 콘텐츠 메시를
    // 64번 비동기 요청하면 로더 in-flight 한도(8)에 걸리므로, 재질 측정 월드는
    // 단위 삼각형 오브젝트 64개에 같은 텍스처·재질을 분배한다.
    const std::size_t objectCount = demoObjectCount(materialCount);
    const auto columns = static_cast<std::size_t>(std::ceil(std::sqrt(static_cast<float>(objectCount))));
    const float spacingX = 0.55f;
    const float spacingY = 0.42f;
    for (std::size_t objectIndex = 0; objectIndex < objectCount; ++objectIndex) {
        const std::size_t column = objectIndex % columns;
        const std::size_t row = objectIndex / columns;
        const float x = (static_cast<float>(column) - 0.5f * static_cast<float>(columns - 1u)) * spacingX;
        const float y = 0.2f + (static_cast<float>(row) * spacingY);
        const math::Transform placementTransform{
            .translation = {x, y, 0.0f},
            .rotationRadians = {0.0f, 0.0f, 0.0f},
            .scale = math::Vec3{0.36f},
        };
        engine.addObject(engine::SceneObject{
            .transform = placementTransform.matrix(),
            .localBounds = kUnitTriangleBounds,
            .color = {1.0f, 1.0f, 1.0f},
            .material = materials[objectIndex % materialCount],
            .space = engine::SceneSpace::World,
        });
    }

    std::size_t textured = 0;
    for (const CachedTexture& cached : textures) {
        if (cached.handle.valid()) {
            ++textured;
        }
    }
    NXT_LOG_INFO(Assets, Loaders, "demo scene requested: meshes={} textures={} materials={}", objectCount, textured,
                 materialCount);
    return true;
}

std::vector<std::string> demoContentPaths() {
    std::vector<std::string> paths;
    for (const DemoPlacement& placement : kDemoPlacements) {
        paths.emplace_back(placement.meshPath);
        if (placement.texturePath != nullptr) {
            paths.emplace_back(placement.texturePath);
        }
    }
    return paths;
}

void buildBenchmarkWorld(engine::Engine& engine, std::uint32_t objectCount) {
    const auto columns = static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<float>(objectCount))));
    const float spacing = 2.5f / static_cast<float>(columns);
    const float triangleScale = spacing * 0.9f;
    const float colorDivisor = static_cast<float>(std::max(columns - 1u, 1u));

    for (std::uint32_t index = 0; index < objectCount; ++index) {
        const std::uint32_t column = index % columns;
        const std::uint32_t row = index / columns;

        const float x = -1.25f + ((static_cast<float>(column) + 0.5f) * spacing);
        const float y = -1.25f + ((static_cast<float>(row) + 0.5f) * spacing);

        const math::Mat4 transform = math::translation(math::Vec3{x, y, 0.5}) * math::scale(triangleScale);

        engine.addObject(engine::SceneObject{
            .transform = transform,
            .localBounds = kUnitTriangleBounds,
            .color = {0.25f + (0.75f * static_cast<float>(column) / colorDivisor),
                      0.25f + (0.75f * static_cast<float>(row) / colorDivisor), 0.55f},
            .space = engine::SceneSpace::Clip,
        });
    }
}

bool buildMeshWorld(engine::Engine& engine, const std::filesystem::path& contentRoot,
                    const std::vector<std::string>& meshPaths, const std::vector<std::string>& texturePaths,
                    assets::AssetOwnership ownership) {
    (void)contentRoot; // EngineDesc::contentRoot가 경로 기준을 소유한다.

    std::size_t textured = 0;
    for (std::size_t meshIndex = 0; meshIndex < meshPaths.size(); ++meshIndex) {
        const char* texturePath = (meshIndex < texturePaths.size()) ? texturePaths[meshIndex].c_str() : nullptr;
        const assets::TextureHandle texture = requestTexture(engine, texturePath, ownership);
        if (texture.valid()) {
            ++textured;
        }

        const assets::MeshHandle handle =
            engine.requestMesh(meshPaths[meshIndex],
                               engine::SceneObject{
                                   .transform = math::translation(meshPosition(meshIndex)),
                                   .color = meshColor(meshIndex),
                                   .texture = texture,
                                   .space = engine::SceneSpace::World,
                               },
                               ownership);
        if (!handle.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "mesh request rejected: path={}", meshPaths[meshIndex]);
            return false;
        }
    }

    NXT_LOG_INFO(Assets, Loaders, "mesh load requested: count={} textures={}", meshPaths.size(), textured);
    return true;
}

namespace {

/**
 * @brief 절차적 fixture 메시가 쓰는 CPU 정점이다.
 *
 * scene_pass의 indexed 메시 vertex layout(position 0, texCoord 12, normal 20)과
 * 같은 32바이트 배치여야 한다. MeshVertex(44바이트)를 그대로 쓰면 stride가 어긋난다.
 */
struct FixtureVertex {
    math::Vec3 position;
    std::array<float, 2> texCoord{};
    math::Vec3 normal;
};

static_assert(sizeof(FixtureVertex) == renderer::kCpuVertexStride,
              "fixture 정점 크기와 GPU 정점 stride가 같아야 한다.");
static_assert(offsetof(FixtureVertex, position) == 0, "position은 offset 0이어야 한다.");
static_assert(offsetof(FixtureVertex, texCoord) == 12, "texCoord는 offset 12여야 한다.");
static_assert(offsetof(FixtureVertex, normal) == 20, "normal은 offset 20이어야 한다.");

constexpr std::array<FixtureVertex, 24> kCubeVertices{{
    // +X
    {{0.5f, -0.5f, -0.5f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}},
    {{0.5f, -0.5f, 0.5f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f}},
    {{0.5f, 0.5f, 0.5f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}},
    {{0.5f, 0.5f, -0.5f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}},
    // -X
    {{-0.5f, -0.5f, 0.5f}, {0.0f, 1.0f}, {-1.0f, 0.0f, 0.0f}},
    {{-0.5f, -0.5f, -0.5f}, {1.0f, 1.0f}, {-1.0f, 0.0f, 0.0f}},
    {{-0.5f, 0.5f, -0.5f}, {1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}},
    {{-0.5f, 0.5f, 0.5f}, {0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}},
    // +Y
    {{-0.5f, 0.5f, -0.5f}, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
    {{0.5f, 0.5f, -0.5f}, {1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
    {{0.5f, 0.5f, 0.5f}, {1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
    {{-0.5f, 0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
    // -Y
    {{-0.5f, -0.5f, 0.5f}, {0.0f, 1.0f}, {0.0f, -1.0f, 0.0f}},
    {{0.5f, -0.5f, 0.5f}, {1.0f, 1.0f}, {0.0f, -1.0f, 0.0f}},
    {{0.5f, -0.5f, -0.5f}, {1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}},
    {{-0.5f, -0.5f, -0.5f}, {0.0f, 0.0f}, {0.0f, -1.0f, 0.0f}},
    // +Z
    {{-0.5f, -0.5f, 0.5f}, {0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},
    {{0.5f, -0.5f, 0.5f}, {1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}},
    {{0.5f, 0.5f, 0.5f}, {1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
    {{-0.5f, 0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
    // -Z
    {{0.5f, -0.5f, -0.5f}, {0.0f, 1.0f}, {0.0f, 0.0f, -1.0f}},
    {{-0.5f, -0.5f, -0.5f}, {1.0f, 1.0f}, {0.0f, 0.0f, -1.0f}},
    {{-0.5f, 0.5f, -0.5f}, {1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}},
    {{0.5f, 0.5f, -0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}},
}};

constexpr std::array<std::uint32_t, 36> kCubeIndices{
    0,  1,  2,  2,  3,  0,  4,  5,  6,  6,  7,  4,  8,  9,  10, 10, 11, 8,
    12, 13, 14, 14, 15, 12, 16, 17, 18, 18, 19, 16, 20, 21, 22, 22, 23, 20,
};

constexpr std::array<FixtureVertex, 4> kPlaneVertices{{
    {{-0.5f, 0.0f, -0.5f}, {0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
    {{0.5f, 0.0f, -0.5f}, {1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}},
    {{0.5f, 0.0f, 0.5f}, {1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
    {{-0.5f, 0.0f, 0.5f}, {0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
}};

constexpr std::array<std::uint32_t, 6> kPlaneIndices{0, 1, 2, 2, 3, 0};

bool addDemoFloor(engine::Engine& engine) {
    using namespace nxt::math;
    using namespace nxt::renderer;

    const MeshHandle floorMesh = engine.createMesh(MeshUploadData{
        .vertices = std::as_bytes(std::span{kPlaneVertices}),
        .vertexStride = kCpuVertexStride,
        .indices = kPlaneIndices,
    });
    if (!floorMesh.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "failed to create demo floor mesh");
        return false;
    }

    // 기본 far 평면(100)보다 훨씬 큰 평면이라 화면에서 가장자리가 보이지 않는다.
    constexpr float kFloorHalfExtent = 5000.0f;
    const Transform floorTransform{
        .translation = {0.0f, 0.0f, 0.0f},
        .rotationRadians = {0.0f, 0.0f, 0.0f},
        .scale = {kFloorHalfExtent * 2.0f, 1.0f, kFloorHalfExtent * 2.0f},
    };
    engine.world().add(SceneProxy{
        .model = floorTransform.matrix(),
        .bounds = Aabb{{-kFloorHalfExtent, 0.0f, -kFloorHalfExtent}, {kFloorHalfExtent, 0.02f, kFloorHalfExtent}},
        .color = {0.28f, 0.29f, 0.32f},
        .texture = {},
        .mesh = floorMesh,
        .space = ObjectSpace::World,
        .metallic = 0.0f,
        .roughness = 0.9f,
        .castsShadow = false,
    });
    return true;
}

} // namespace

bool buildShadowFixtureWorld(engine::Engine& engine) {
    using namespace nxt::math;
    using namespace nxt::renderer;

    // 1. 절차적 평면·박스 메시를 올린다. 정점 stride는 scene_pass의 CPU 정점 배치와 같다.
    const MeshHandle cubeMesh = engine.createMesh(MeshUploadData{
        .vertices = std::as_bytes(std::span{kCubeVertices}),
        .vertexStride = kCpuVertexStride,
        .indices = kCubeIndices,
    });
    const MeshHandle planeMesh = engine.createMesh(MeshUploadData{
        .vertices = std::as_bytes(std::span{kPlaneVertices}),
        .vertexStride = kCpuVertexStride,
        .indices = kPlaneIndices,
    });
    if (!cubeMesh.valid() || !planeMesh.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "failed to create shadow fixture meshes");
        return false;
    }

    // 2. 고도 45도·방위각 30도의 비스듬한 방향광을 설정한다(표면 -> 광원).
    const float elevation = 45.0f * (renderer::kPiRadians / 180.0f);
    const float azimuth = 30.0f * (renderer::kPiRadians / 180.0f);
    const Vec3 lightDirection = normalized(Vec3{
        std::sin(elevation) * std::cos(azimuth),
        std::cos(elevation),
        std::sin(elevation) * std::sin(azimuth),
    });
    engine.setDirectionalLight(engine::DirectionalLight{
        .direction = lightDirection,
        .color = {1.0f, 1.0f, 1.0f},
        .intensity = 3.0f,
        .ambient = {0.03f, 0.03f, 0.03f},
    });

    // 3. 바닥·상자·얇은 판·추가 상자를 World 공간에 배치한다.
    //    바닥은 8x8m로 두어 1024~2048 해상도에서도 텍셀이 지나치게 커지지 않게 한다.
    const auto addObject = [&engine](const Mat4& model, const Aabb& bounds, const Vec3& color, MeshHandle mesh,
                                     float metallic, float roughness) {
        engine.world().add(SceneProxy{
            .model = model,
            .bounds = bounds,
            .color = color,
            .texture = {},
            .mesh = mesh,
            .space = ObjectSpace::World,
            .metallic = metallic,
            .roughness = roughness,
        });
    };

    const Transform floorTransform{
        .translation = {0.0f, 0.0f, 0.0f},
        .rotationRadians = {0.0f, 0.0f, 0.0f},
        .scale = {8.0f, 1.0f, 8.0f},
    };
    addObject(floorTransform.matrix(), Aabb{{-4.0f, 0.0f, -4.0f}, {4.0f, 0.01f, 4.0f}}, {0.30f, 0.30f, 0.35f},
              planeMesh, 0.0f, 0.9f);

    const Transform boxTransform{
        .translation = {0.0f, 0.5f, 0.0f},
        .rotationRadians = {0.0f, 0.0f, 0.0f},
        .scale = {1.0f, 1.0f, 1.0f},
    };
    addObject(boxTransform.matrix(), Aabb{{-0.5f, 0.0f, -0.5f}, {0.5f, 1.0f, 0.5f}}, {0.80f, 0.40f, 0.20f},
              cubeMesh, 0.1f, 0.7f);

    // 얇은 수직 판(2m x 2m x 0.02m)이다. 넓은 면의 acne와 얇은 그림자를 함께 본다.
    const Transform plateTransform{
        .translation = {-1.8f, 1.0f, -0.5f},
        .rotationRadians = {0.0f, 0.0f, 0.0f},
        .scale = {2.0f, 2.0f, 0.02f},
    };
    addObject(plateTransform.matrix(), Aabb{{-2.8f, 0.0f, -0.51f}, {-0.8f, 2.0f, -0.49f}}, {0.90f, 0.90f, 0.20f},
              cubeMesh, 0.0f, 0.3f);

    const Transform farBoxTransform{
        .translation = {2.0f, 0.6f, -1.2f},
        .rotationRadians = {0.0f, 0.0f, 0.0f},
        .scale = {0.8f, 1.2f, 0.8f},
    };
    addObject(farBoxTransform.matrix(), Aabb{{1.6f, 0.0f, -1.6f}, {2.4f, 1.2f, -0.8f}}, {0.20f, 0.60f, 0.80f},
              cubeMesh, 0.3f, 0.5f);

    NXT_LOG_INFO(Renderer, World, "shadow fixture world built: objects={} light=({:.3f},{:.3f},{:.3f})",
                 engine.world().objectCount(), lightDirection.x, lightDirection.y, lightDirection.z);
    return true;
}

bool buildInstancedWorld(engine::Engine& engine, std::uint32_t instanceCount) {
    using namespace nxt::math;
    using namespace nxt::renderer;

    if (instanceCount == 0) {
        NXT_LOG_ERROR(Renderer, World, "instanced world rejected: instanceCount=0");
        return false;
    }

    const MeshHandle cubeMesh = engine.createMesh(MeshUploadData{
        .vertices = std::as_bytes(std::span{kCubeVertices}),
        .vertexStride = kCpuVertexStride,
        .indices = kCubeIndices,
    });
    if (!cubeMesh.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "failed to create instanced world mesh");
        return false;
    }

    // 카메라 앞 평면에 촘촘한 그리드를 만든다. 기본 카메라(eye 0,2,4 -> target 0,0,0)의
    // 시야 안에 들어오도록 폭 8m, 높이 4.5m로 잡는다.
    constexpr float kGridWidth = 8.0f;
    constexpr float kGridHeight = 4.5f;
    const auto columns = static_cast<std::uint32_t>(
        std::ceil(std::sqrt(static_cast<float>(instanceCount) * (kGridWidth / kGridHeight))));
    const std::uint32_t rows = (instanceCount + columns - 1u) / columns;
    const float spacingX = kGridWidth / static_cast<float>(columns);
    const float spacingY = kGridHeight / static_cast<float>(rows);
    const float cellSize = std::min(spacingX, spacingY) * 0.8f;
    const float halfCell = cellSize * 0.5f;

    for (std::uint32_t index = 0; index < instanceCount; ++index) {
        const std::uint32_t column = index % columns;
        const std::uint32_t row = index / columns;
        const float x = (-0.5f * kGridWidth) + ((static_cast<float>(column) + 0.5f) * spacingX);
        const float y = (0.5f * kGridHeight) - ((static_cast<float>(row) + 0.5f) * spacingY);

        const Mat4 model = translation(Vec3{x, y, 0.0f}) * scale(cellSize);
        const Aabb bounds{
            .min = {x - halfCell, y - halfCell, -halfCell},
            .max = {x + halfCell, y + halfCell, halfCell},
        };
        const float u = static_cast<float>(column) / static_cast<float>(std::max(columns - 1u, 1u));
        const float v = static_cast<float>(row) / static_cast<float>(std::max(rows - 1u, 1u));

        engine.world().add(SceneProxy{
            .model = model,
            .bounds = bounds,
            .color = {0.25f + (0.75f * u), 0.25f + (0.75f * v), 0.55f},
            .texture = {},
            .mesh = cubeMesh,
            .space = ObjectSpace::World,
            .metallic = 0.0f,
            .roughness = 0.8f,
        });
    }

    NXT_LOG_INFO(Renderer, World, "instanced world built: instances={} mesh={} grid={}x{} cell={:.4f}",
                 instanceCount, cubeMesh.index(), columns, rows, cellSize);
    return true;
}

bool buildSceneWorld(engine::Engine& engine, const Options& options, SceneKind sceneKind,
                     assets::AssetOwnership ownership) {
    switch (sceneKind) {
        case SceneKind::Demo:
            return buildDemoWorld(engine, ownership, options.materialCount);
        case SceneKind::Mesh:
            return buildMeshWorld(engine, options.contentRoot, options.meshPaths, options.texturePaths, ownership);
        case SceneKind::Objects:
            buildBenchmarkWorld(engine, options.objectCount);
            NXT_LOG_INFO(Renderer, World, "world built: objects={} culling={} present={} profiler={}",
                         engine.world().objectCount(), options.features.culling ? "on" : "off",
                         presentModeName(options.presentMode), options.features.profiler ? "on" : "off");
            return true;
        case SceneKind::ShadowFixture:
            return buildShadowFixtureWorld(engine);
        case SceneKind::Instances:
            return buildInstancedWorld(engine, options.instanceCount);
    }
    return false;
}

} // namespace nxt::sandbox
