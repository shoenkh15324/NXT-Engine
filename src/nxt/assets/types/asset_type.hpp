#pragma once

#include <cstdint>
#include <nxt/core/handle/handle.hpp>

namespace nxt::assets {

struct MeshTag;
struct TextureTag;

/// @brief CPU 메시 요청을 가리키는 세대 핸들이다.
using MeshHandle = nxt::core::handle::Handle<MeshTag>;

/// @brief CPU 이미지 요청을 가리키는 세대 핸들이다.
using TextureHandle = nxt::core::handle::Handle<TextureTag>;

/**
 * @brief AssetManager가 추적하는 CPU 요청 상태이다.
 *
 * GPU 준비 상태는 포함하지 않는다. CpuReady는 업로드 가능한 CPU 데이터가
 * 준비됐다는 뜻일 뿐이며, draw 가능 여부는 renderer/world가 별도로 관리한다.
 */
enum class AssetState : std::uint8_t {
    Queued = 0,
    Loading,
    CpuReady,
    Failed,
    Count
};

} // namespace nxt::assets
