#pragma once

#include <nxt/core/handle/handle.hpp>

namespace nxt::renderer {

namespace handle = ::nxt::core::handle;

/// @brief GPU Texture 핸들을 다른 핸들과 구분하는 태그이다.
struct GpuTextureTag;

/// @brief renderer가 소유한 GPU Texture를 가리키는 세대 핸들이다.
using TextureHandle = handle::Handle<GpuTextureTag>;

} // namespace nxt::renderer
