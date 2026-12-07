#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <utility>

namespace nxt::renderer {

TextureHandle TextureRegistry::add(const rhi::Device& device, const rhi::DescriptorPool& pool, GpuTexture texture) {
    const TextureHandle handle = handles_.create();
    if (!handle.valid()) {
        // 소유권을 넘겨받았으므로 등록에 실패하면 여기서 자원을 해제한다.
        texture.destroy(device, pool);
        return {};
    }

    if (entries_.size() <= handle.index()) {
        entries_.resize(static_cast<std::size_t>(handle.index()) + 1u);
    }

    gpuBytes_ += texture.gpuBytes;
    ++count_;
    entries_[handle.index()].emplace(std::move(texture));
    return handle;
}

const GpuTexture* TextureRegistry::find(TextureHandle handle) const noexcept {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        return nullptr;
    }

    const std::optional<GpuTexture>& entry = entries_[handle.index()];
    return entry ? &*entry : nullptr;
}

bool TextureRegistry::remove(const rhi::Device& device, const rhi::DescriptorPool& pool,
                             TextureHandle handle) noexcept {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        return false;
    }

    std::optional<GpuTexture>& entry = entries_[handle.index()];
    if (!entry) {
        return false;
    }

    const std::uint64_t bytes = entry->gpuBytes;
    NXT_ASSERT(count_ > 0);
    NXT_ASSERT(gpuBytes_ >= bytes);
    --count_;
    gpuBytes_ -= bytes;

    entry->destroy(device, pool);
    entry.reset();
    handles_.destroy(handle);
    return true;
}

void TextureRegistry::clear(const rhi::Device& device, const rhi::DescriptorPool& pool) noexcept {
    for (std::optional<GpuTexture>& entry : entries_) {
        if (entry) {
            entry->destroy(device, pool);
            entry.reset();
        }
    }

    count_ = 0;
    gpuBytes_ = 0;
}

} // namespace nxt::renderer
