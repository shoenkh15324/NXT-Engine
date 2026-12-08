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
                                    renderer::TextureHandle texture) noexcept {
    return renderer::SceneProxy{
        .transform = worldTransform,
        .bounds = worldBounds,
        .color = object.color,
        .texture = texture,
        .mesh = mesh,
        .space = toObjectSpace(object.space),
    };
}

} // namespace nxt::engine
