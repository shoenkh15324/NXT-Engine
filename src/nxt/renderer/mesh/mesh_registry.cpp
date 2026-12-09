#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <utility>

namespace nxt::renderer {

MeshHandle MeshRegistry::add(const rhi::Device& device, GpuMesh mesh, MeshDrawRange draw) {
    const MeshHandle handle = handles_.create();
    if (!handle.valid()) {
        // 소유권을 넘겨받았으므로 등록에 실패하면 여기서 버퍼를 해제한다.
        mesh.destroy(device);
        return {};
    }

    if (entries_.size() <= handle.index()) {
        entries_.resize(static_cast<std::size_t>(handle.index()) + 1u);
    }

    gpuBytes_ += mesh.vertexBytes + mesh.indexBytes;
    ++count_;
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

    const std::uint64_t bytes = entry->mesh.vertexBytes + entry->mesh.indexBytes;
    NXT_ASSERT(count_ > 0);
    NXT_ASSERT(gpuBytes_ >= bytes);
    --count_;
    gpuBytes_ -= bytes;

    entry->mesh.destroy(device);
    entry.reset();
    handles_.destroy(handle);
    return true;
}

std::optional<GpuMesh> MeshRegistry::detach(MeshHandle handle) noexcept {
    if(!handles_.contains(handle) || (handle.index() >= entries_.size())){
        return std::nullopt;
    }

    std::optional<GpuMeshEntry>& entry = entries_[handle.index()];
    if(!entry){
        return std::nullopt;
    }

    const std::uint64_t bytes = entry->mesh.vertexBytes + entry->mesh.indexBytes;
    NXT_ASSERT(count_ > 0);
    NXT_ASSERT(gpuBytes_ >= bytes);
    --count_;
    gpuBytes_ -= bytes;

    GpuMesh mesh = std::move(entry->mesh);
    entry.reset();
    handles_.destroy(handle);
    return mesh;
}

void MeshRegistry::clear(const rhi::Device& device) noexcept {
    for (std::optional<GpuMeshEntry>& entry : entries_) {
        if (entry) {
            entry->mesh.destroy(device);
            entry.reset();
        }
    }

    count_ = 0;
    gpuBytes_ = 0;
}

} // namespace nxt::renderer
