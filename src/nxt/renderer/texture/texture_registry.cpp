#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <utility>

namespace nxt::renderer {

void TextureRegistry::releaseTexture(const rhi::Device& device, GpuTexture& texture) noexcept {
    if ((bindlessHeap_ != nullptr) && (texture.bindlessIndex != kInvalidBindlessIndex)) {
        (void)bindlessHeap_->free(BindlessDescriptorType::SampledImage, texture.bindlessIndex);
    }
    const rhi::DescriptorPool pool = (descriptorPool_ != nullptr) ? *descriptorPool_ : rhi::DescriptorPool{};
    texture.destroy(device, pool);
}

TextureHandle TextureRegistry::add(const rhi::Device& device, GpuTexture texture) {
    const TextureHandle handle = handles_.create();
    if (!handle.valid()) {
        // 소유권을 넘겨받았으므로 등록에 실패하면 여기서 자원과 인덱스를 해제한다.
        releaseTexture(device, texture);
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

TextureHandle TextureRegistry::reserve() {
    const TextureHandle handle = handles_.create();
    if (!handle.valid()) {
        return {};
    }

    if (entries_.size() <= handle.index()) {
        entries_.resize(static_cast<std::size_t>(handle.index()) + 1u);
    }

    ++reserved_;
    return handle;
}

bool TextureRegistry::fill(const rhi::Device& device, TextureHandle handle, GpuTexture texture) {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        releaseTexture(device, texture);
        return false;
    }

    std::optional<GpuTexture>& entry = entries_[handle.index()];
    if (entry) {
        // 이미 채워진 슬롯이다. 새 텍스처는 소유자가 없으므로 즉시 파괴한다.
        releaseTexture(device, texture);
        return false;
    }

    NXT_ASSERT(reserved_ > 0);
    --reserved_;
    gpuBytes_ += texture.gpuBytes;
    ++count_;
    entry.emplace(std::move(texture));
    return true;
}

bool TextureRegistry::contains(TextureHandle handle) const noexcept {
    return handles_.contains(handle);
}

bool TextureRegistry::remove(const rhi::Device& device, TextureHandle handle) noexcept {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        return false;
    }

    std::optional<GpuTexture>& entry = entries_[handle.index()];
    if (entry) {
        const std::uint64_t bytes = entry->gpuBytes;
        NXT_ASSERT(count_ > 0);
        NXT_ASSERT(gpuBytes_ >= bytes);
        --count_;
        gpuBytes_ -= bytes;

        releaseTexture(device, *entry);
        entry.reset();
    } else {
        // 아직 채워지지 않은 예약 슬롯이다.
        NXT_ASSERT(reserved_ > 0);
        --reserved_;
    }

    handles_.destroy(handle);
    return true;
}

std::optional<GpuTexture> TextureRegistry::detach(TextureHandle handle) noexcept {
    if (!handles_.contains(handle) || (handle.index() >= entries_.size())) {
        return std::nullopt;
    }

    std::optional<GpuTexture>& entry = entries_[handle.index()];
    if (!entry) {
        // 아직 채워지지 않은 예약 슬롯이다.
        NXT_ASSERT(reserved_ > 0);
        --reserved_;
        handles_.destroy(handle);
        return std::nullopt;
    }

    const std::uint64_t bytes = entry->gpuBytes;
    NXT_ASSERT(count_ > 0);
    NXT_ASSERT(gpuBytes_ >= bytes);
    --count_;
    gpuBytes_ -= bytes;

    GpuTexture texture = std::move(*entry);
    entry.reset();
    handles_.destroy(handle);
    return texture;
}

void TextureRegistry::clear(const rhi::Device& device) noexcept {
    for (std::optional<GpuTexture>& entry : entries_) {
        if (entry) {
            releaseTexture(device, *entry);
            entry.reset();
        }
    }

    count_ = 0;
    reserved_ = 0;
    gpuBytes_ = 0;
}

} // namespace nxt::renderer
