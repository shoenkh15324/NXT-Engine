#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <utility>

namespace nxt::renderer {

MeshHandle MeshRegistry::add(GpuMesh mesh, MeshDrawRange draw) {
    const MeshHandle handle = handles_.create();
    if (!handle.valid()) {
        return {};
    }

    if (entries_.size() <= handle.index()) {
        entries_.resize(static_cast<std::size_t>(handle.index()) + 1u);
    }

    entries_[handle.index()].emplace(GpuMeshEntry{std::move(mesh), draw});
    return handle;
}

const GpuMeshEntry* MeshRegistry::find(MeshHandle handle) const noexcept {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        return nullptr;
    }

    const std::optional<GpuMeshEntry>& entry = entries_[handle.index()];
    return entry ? &*entry : nullptr;
}

bool MeshRegistry::remove(const rhi::Device& device, MeshHandle handle) noexcept {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        return false;
    }

    std::optional<GpuMeshEntry>& entry = entries_[handle.index()];
    if (!entry) {
        return false;
    }

    entry->mesh.destroy(device);
    entry.reset();
    handles_.destroy(handle);
    return true;
}

void MeshRegistry::clear(const rhi::Device& device) noexcept {
    for (std::optional<GpuMeshEntry>& entry : entries_) {
        if (entry) {
            entry->mesh.destroy(device);
            entry.reset();
        }
    }
}

} // namespace nxt::renderer
