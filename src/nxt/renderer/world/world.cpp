#include <nxt/renderer/world/world.hpp>
#include <utility>

namespace nxt::renderer {

void World::add(SceneProxy object) {
    objects_.push_back(std::move(object));
}

std::size_t World::objectCount() const noexcept {
    return objects_.size();
}

std::span<const SceneProxy> World::objects() const noexcept {
    return objects_;
}

void World::clear() noexcept {
    objects_.clear();
}

} // namespace nxt::renderer
