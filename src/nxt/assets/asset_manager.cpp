#include <nxt/assets/asset_manager.hpp>
#include <nxt/core/diagnostics/assert.hpp>
#include <utility>

namespace nxt::assets {

MeshHandle AssetManager::request(std::string path) {
    const MeshHandle handle = handles_.create();
    if (!handle.valid()) {
        return handle;
    }

    const std::size_t index = handle.index();
    if (requests_.size() <= index) {
        requests_.resize(index + 1);
    }

    Request& request = requests_[index];
    request = Request{};
    request.path = std::move(path);
    request.state = AssetState::Queued;
    request.error = gltf::GltfError::None;
    ++liveCount_;
    return handle;
}

bool AssetManager::beginLoad(MeshHandle handle) noexcept {
    Request* request = find(handle);
    if ((request == nullptr) || (request->state != AssetState::Queued)) {
        return false;
    }

    request->state = AssetState::Loading;
    return true;
}

bool AssetManager::complete(MeshHandle handle, CpuMesh mesh) {
    Request* request = find(handle);
    if ((request == nullptr) || (request->state != AssetState::Loading)) {
        return false;
    }

    request->mesh = std::move(mesh);
    request->error = gltf::GltfError::None;
    request->state = AssetState::CpuReady;
    cpuBytes_ += request->mesh.byteSize();
    ++cpuReady_;
    return true;
}

bool AssetManager::fail(MeshHandle handle, gltf::GltfError error) noexcept {
    if (error == gltf::GltfError::None) {
        return false;
    }

    Request* request = find(handle);
    if (request == nullptr) {
        return false;
    }

    if ((request->state != AssetState::Queued) && (request->state != AssetState::Loading)) {
        return false;
    }

    request->mesh = CpuMesh{};
    request->error = error;
    request->state = AssetState::Failed;
    return true;
}

bool AssetManager::unload(MeshHandle handle) noexcept {
    if (!handles_.contains(handle)) {
        return false;
    }

    const std::size_t index = handle.index();
    if (index >= requests_.size()) {
        return false;
    }

    if (!handles_.destroy(handle)) {
        return false;
    }

    Request& request = requests_[index];
    if (request.state == AssetState::CpuReady) {
        NXT_ASSERT(cpuReady_ > 0);
        NXT_ASSERT(cpuBytes_ >= request.mesh.byteSize());
        --cpuReady_;
        cpuBytes_ -= request.mesh.byteSize();
    }
    request = Request{};

    NXT_ASSERT(liveCount_ > 0);
    --liveCount_;
    return true;
}

const CpuMesh* AssetManager::resolve(MeshHandle handle) const noexcept {
    const Request* request = find(handle);
    if ((request == nullptr) || (request->state != AssetState::CpuReady)) {
        return nullptr;
    }

    return &request->mesh;
}

std::optional<AssetState> AssetManager::state(MeshHandle handle) const noexcept {
    const Request* request = find(handle);
    if (request == nullptr) {
        return std::nullopt;
    }

    return request->state;
}

std::optional<gltf::GltfError> AssetManager::error(MeshHandle handle) const noexcept {
    const Request* request = find(handle);
    if (request == nullptr || request->state != AssetState::Failed) {
        return {};
    }

    return request->error;
}

std::string_view AssetManager::path(MeshHandle handle) const noexcept {
    const Request* request = find(handle);
    if (request == nullptr) {
        return {};
    }

    return request->path;
}

AssetManager::Request* AssetManager::find(MeshHandle handle) noexcept {
    if (!handles_.contains(handle)) {
        return nullptr;
    }

    const std::size_t index = handle.index();
    if (index >= requests_.size()) {
        return nullptr;
    }

    return &requests_[index];
}

const AssetManager::Request* AssetManager::find(MeshHandle handle) const noexcept {
    if (!handles_.contains(handle)) {
        return nullptr;
    }

    const std::size_t index = handle.index();
    if (index >= requests_.size()) {
        return nullptr;
    }

    return &requests_[index];
}

} // namespace nxt::assets
