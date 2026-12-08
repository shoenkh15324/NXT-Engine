#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/world/world.hpp>

namespace nxt::sandbox {

namespace {

namespace assets = ::nxt::assets;
namespace math = ::nxt::math;
namespace renderer = ::nxt::renderer;

/// @brief 단위 삼각형의 clip 공간 경계이다.
constexpr math::Aabb kUnitTriangleBounds{
    .min = {-0.5f, -0.5f, 0.0f},
    .max = {0.5f, 0.5f, 0.0f},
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
        return {-0.5f, 0.0f, -2.0f};
    }
    if (index == 1) {
        return {0.2f, 0.0f, -3.5f};
    }
    return {20.0f + static_cast<float>(index), 0.0f, -2.0f};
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

} // namespace

void buildBenchmarkWorld(renderer::World& world, std::uint32_t objectCount) {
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

        world.add(renderer::WorldObject{
            .transform = transform,
            .bounds = math::transformed(kUnitTriangleBounds, transform),
            .color = {0.25f + (0.75f * static_cast<float>(column) / colorDivisor),
                      0.25f + (0.75f * static_cast<float>(row) / colorDivisor), 0.55f},
            .space = renderer::ObjectSpace::Clip,
        });
    }
}

bool buildMeshWorld(engine::Engine& engine, const std::filesystem::path& contentRoot,
                    const std::vector<std::string>& meshPaths, const std::vector<std::string>& texturePaths) {
    (void)contentRoot; // EngineDesc::contentRoot가 경로 기준을 소유한다.

    std::size_t textured = 0;
    for (std::size_t meshIndex = 0; meshIndex < meshPaths.size(); ++meshIndex) {
        renderer::TextureHandle texture{};
        if (meshIndex < texturePaths.size()) {
            texture = engine.requestTexture(texturePaths[meshIndex]);
            if (texture.valid()) {
                ++textured;
            } else {
                // 요청 거부는 즉시 알 수 있지만, 실제 디코딩·업로드 실패는 엔진이
                // 비동기 완료 시점에 로그를 남기고 예약 핸들을 파괴한다.
                NXT_LOG_WARN(Assets, Loaders, "texture request rejected, using base color factor: path={}",
                             texturePaths[meshIndex]);
            }
        }

        const assets::MeshHandle handle =
            engine.requestMesh(meshPaths[meshIndex], renderer::WorldObject{
                                                         .transform = math::translation(meshPosition(meshIndex)),
                                                         .color = meshColor(meshIndex),
                                                         .texture = texture,
                                                         .space = renderer::ObjectSpace::World,
                                                     });
        if (!handle.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "mesh request rejected: path={}", meshPaths[meshIndex]);
            return false;
        }
    }

    NXT_LOG_INFO(Assets, Loaders, "mesh load requested: count={} textures={}", meshPaths.size(), textured);
    return true;
}

} // namespace nxt::sandbox
