#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/transform.hpp>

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
 * @brief 기본 데모에서 보여 줄 쿼드 배치 하나이다.
 *
 * meshPath는 content 기준 경로이고, texturePath가 nullptr이면 baseColorFactor
 * 단색으로 그린다.
 */
struct DemoPlacement {
    const char* meshPath;
    const char* texturePath;
    math::Vec3 position;
    math::Vec3 rotationRadians;
    float scale;
    math::Vec3 color;
};

/// @brief 기본 실행에서 쓰는 Phase 2 데모 씬이다.
///
/// 경로는 NXT_FIXTURES_DIR 기준이다. PNG·JPEG 디코더와 비동기 업로드가 같은
/// 자산을 쓰므로 테스트 fixture를 그대로 데모 콘텐츠로 쓴다. 세 쿼드는 위치·
/// 회전·크기를 모두 다르게 두어 3-C1의 모델 변환을 눈으로 확인할 수 있게 한다.
constexpr DemoPlacement kDemoPlacements[] = {
    {"texture/uv_quad.gltf",
     "texture/uv_quad.gltf",
     {-1.7f, 0.45f, -2.5f},
     {-0.15f, 0.35f, 0.10f},
     0.60f,
     {1.0f, 1.0f, 1.0f}},
    {"texture/uv_quad_jpeg.gltf",
     "texture/uv_quad_jpeg.gltf",
     {0.0f, 0.56f, -3.8f},
     {0.10f, -0.30f, -0.12f},
     0.75f,
     {1.0f, 1.0f, 1.0f}},
    {"texture/uv_quad.gltf", nullptr, {1.7f, 0.68f, -5.1f}, {0.20f, 0.45f, 0.15f}, 0.90f, {0.35f, 0.85f, 1.0f}},
};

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

bool buildDemoWorld(engine::Engine& engine, assets::AssetOwnership ownership) {
    std::size_t textured = 0;
    for (const DemoPlacement& placement : kDemoPlacements) {
        const assets::TextureHandle texture = requestTexture(engine, placement.texturePath, ownership);
        if (texture.valid()) {
            ++textured;
        }

        const math::Transform placementTransform{
            .translation = placement.position,
            .rotationRadians = placement.rotationRadians,
            .scale = math::Vec3{placement.scale},
        };
        const math::Mat4 model = placementTransform.matrix();

        const assets::MeshHandle handle = engine.requestMesh(placement.meshPath,
                                                             engine::SceneObject{
                                                                 .transform = model,
                                                                 .color = placement.color,
                                                                 .texture = texture,
                                                                 .space = engine::SceneSpace::World,
                                                             },
                                                             ownership);
        if (!handle.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "demo mesh request rejected: path={}", placement.meshPath);
            return false;
        }
    }

    NXT_LOG_INFO(Assets, Loaders, "demo scene requested: meshes={} textures={}", std::size(kDemoPlacements), textured);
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
