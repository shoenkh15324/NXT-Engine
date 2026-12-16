#include <nxt/engine/scene/scene_proxy_bridge.hpp>

namespace nxt::engine {

namespace {

[[nodiscard]]
constexpr renderer::ObjectSpace toObjectSpace(SceneSpace space) noexcept {
    return (space == SceneSpace::Clip) ? renderer::ObjectSpace::Clip : renderer::ObjectSpace::World;
}

} // namespace

renderer::SceneProxy makeSceneProxy(const SceneObject& object, const math::Mat4& worldTransform,
                                    const math::Aabb& worldBounds, renderer::MeshHandle mesh,
                                    const MaterialSnapshot& material) noexcept {
    return renderer::SceneProxy{
        .model = worldTransform,
        .bounds = worldBounds,
        .color = material.baseColor,
        .texture = material.texture,
        .mesh = mesh,
        .space = toObjectSpace(object.space),
        .metallic = material.metallic,
        .roughness = material.roughness,
    };
}

} // namespace nxt::engine
