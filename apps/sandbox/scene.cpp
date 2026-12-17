#include "scene.hpp"

#include <algorithm>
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
 * 첫 4개는 기본 데모 배치를 그대로 쓴다. 8개 이상이면 같은 콘텐츠를 뒤쪽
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

} // namespace

std::size_t demoObjectCount(std::uint32_t materialCount) noexcept {
    if (materialCount == 0) {
        return kDemoMeshCount;
    }
    return std::max<std::size_t>(materialCount, kDemoMaterialSceneObjects);
}

std::size_t demoMaterialCount(std::uint32_t materialCount) noexcept {
    return (materialCount == 0) ? kDefaultDemoMaterialCount : materialCount;
}

bool buildDemoWorld(engine::Engine& engine, assets::AssetOwnership ownership, std::uint32_t materialCount) {
    if (materialCount == 0) {
        std::size_t textured = 0;
        for (const DemoPlacement& placement : kDemoPlacements) {
            const assets::TextureHandle texture = requestTexture(engine, placement.texturePath, ownership);
            if (texture.valid()) {
                ++textured;
            }

            const assets::MaterialHandle material =
                engine.createMaterial(assets::MaterialDesc{
                    .name = placement.name,
                    .baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f},
                    .metallic = placement.metallic,
                    .roughness = placement.roughness,
                    .baseColorTexture = texture,
                });

            const math::Transform placementTransform{
                .translation = placement.position,
                .rotationRadians = placement.rotationRadians,
                .scale = math::Vec3{placement.scale},
            };
            const math::Mat4 model = placementTransform.matrix();

            const assets::MeshHandle handle =
                engine.requestMesh(placement.meshPath,
                                   engine::SceneObject{
                                       .transform = model,
                                       .color = {1.0f, 1.0f, 1.0f},
                                       .texture = texture,
                                       .material = material,
                                       .space = engine::SceneSpace::World,
                                   },
                                   ownership);
            if (!handle.valid()) {
                NXT_LOG_ERROR(Assets, Loaders, "demo mesh request rejected: path={}", placement.meshPath);
                return false;
            }
        }

        NXT_LOG_INFO(Assets, Loaders, "demo scene requested: meshes={} textures={} materials={}",
                     std::size(kDemoPlacements), textured, kDefaultDemoMaterialCount);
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
        const assets::MaterialHandle material =
            engine.createMaterial(assets::MaterialDesc{
                .name = std::format("{} #{}", source.name, materialIndex + 1u),
                .baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f},
                .metallic = source.metallic,
                .roughness = source.roughness,
                .baseColorTexture = texture,
            });
        if (!material.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "demo material rejected: index={}", materialIndex);
            return false;
        }
        materials.push_back(material);
    }

    const std::size_t objectCount = demoObjectCount(materialCount);
    for (std::size_t objectIndex = 0; objectIndex < objectCount; ++objectIndex) {
        const DemoPlacement& source = kDemoPlacements[objectIndex % std::size(kDemoPlacements)];
        const DemoLayout layout = demoLayoutAt(objectIndex);
        const math::Transform placementTransform{
            .translation = layout.position,
            .rotationRadians = layout.rotationRadians,
            .scale = math::Vec3{layout.scale},
        };

        const assets::MeshHandle handle =
            engine.requestMesh(source.meshPath,
                               engine::SceneObject{
                                   .transform = placementTransform.matrix(),
                                   .color = {1.0f, 1.0f, 1.0f},
                                   .material = materials[objectIndex % materialCount],
                                   .space = engine::SceneSpace::World,
                               },
                               ownership);
        if (!handle.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "demo mesh request rejected: path={}", source.meshPath);
            return false;
        }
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

} // namespace nxt::sandbox
