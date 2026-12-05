#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>

namespace nxt::sandbox {

namespace {

namespace assets = ::nxt::assets;
namespace gltf = ::nxt::assets::gltf;
namespace math = ::nxt::math;
namespace renderer = ::nxt::renderer;

/// @brief 단위 삼각형의 clip 공간 경계이다.
constexpr math::Aabb kUnitTriangleBounds{
    .min = {-0.5f, -0.5f, 0.0f},
    .max = {0.5f, 0.5f, 0.0f},
};

/**
 * @brief glTF의 column-major 16개 float를 Mat4로 옮긴다.
 */
[[nodiscard]]
math::Mat4 columnMajorMat4(const std::array<float, 16>& elements) noexcept {
    math::Mat4 matrix;
    for (std::uint32_t row = 0; row < 4; ++row) {
        for (std::uint32_t column = 0; column < 4; ++column) {
            matrix(row, column) = elements[(column * 4u) + row];
        }
    }
    return matrix;
}

/// @brief CpuBounds를 math::Aabb로 옮긴다.
[[nodiscard]]
math::Aabb cpuBoundsToAabb(const assets::CpuBounds& bounds) noexcept {
    return {
        .min = {bounds.min[0], bounds.min[1], bounds.min[2]},
        .max = {bounds.max[0], bounds.max[1], bounds.max[2]},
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
                    const std::vector<std::string>& meshPaths) {
    for (std::size_t meshIndex = 0; meshIndex < meshPaths.size(); ++meshIndex) {
        const std::string& meshPath = meshPaths[meshIndex];
        const gltf::GltfLoadResult loaded = gltf::loadGltfFile(contentRoot, meshPath);
        if (!loaded.ok()) {
            NXT_LOG_ERROR(Assets, Loaders, "mesh load failed: error={} path={} detail={}",
                          static_cast<int>(loaded.error), meshPath, loaded.detail);
            return false;
        }

        NXT_LOG_INFO(Assets, Loaders, "mesh loaded: vertices={} indices={} indexed={}", loaded.mesh.vertexCount(),
                     loaded.mesh.indexCount(), loaded.mesh.indexed());

        const renderer::MeshHandle handle = engine.createMesh(renderer::MeshUploadData{
            .vertices = std::as_bytes(std::span{loaded.mesh.vertices}),
            .vertexStride = static_cast<std::uint32_t>(sizeof(assets::CpuVertex)),
            .indices = loaded.mesh.indices,
        });
        if (!handle.valid()) {
            NXT_LOG_ERROR(Assets, Loaders, "mesh upload failed: path={}", meshPath);
            return false;
        }

        const math::Mat4 nodeTransform = columnMajorMat4(loaded.mesh.transform);
        const math::Aabb localBounds = cpuBoundsToAabb(loaded.mesh.bounds);
        const math::Mat4 worldTransform = math::translation(meshPosition(meshIndex)) * nodeTransform;

        engine.world().add(renderer::WorldObject{
            .transform = worldTransform,
            .bounds = math::transformed(localBounds, worldTransform),
            .color = meshColor(meshIndex),
            .mesh = handle,
            .space = renderer::ObjectSpace::World,
        });
    }

    NXT_LOG_INFO(Renderer, World, "mesh world built: objects={}", engine.world().objectCount());
    return true;
}

} // namespace nxt::sandbox
