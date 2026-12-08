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

void Scene::registerOwnedMesh(assets::MeshHandle handle) {
    ownedMeshes_.push_back(handle);
}

void Scene::registerOwnedTexture(assets::TextureHandle handle) {
    ownedTextures_.push_back(handle);
}

std::span<const assets::MeshHandle> Scene::ownedMeshes() const noexcept {
    return ownedMeshes_;
}

std::span<const assets::TextureHandle> Scene::ownedTextures() const noexcept {
    return ownedTextures_;
}

void Scene::clear() {
    objects_.clear();
    ownedMeshes_.clear();
    ownedTextures_.clear();
}

} // namespace nxt::engine
