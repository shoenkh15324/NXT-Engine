#include <nxt/engine/scene/scene.hpp>
#include <utility>

namespace nxt::engine {

void Scene::add(SceneObject object) {
    objects_.push_back(std::move(object));
}

std::size_t Scene::objectCount() const noexcept {
    return objects_.size();
}

std::span<const SceneObject> Scene::objects() const noexcept {
    return objects_;
}

} // namespace nxt::engine
