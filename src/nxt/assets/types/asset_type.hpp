#pragma once

#include <cstdint>
#include <nxt/core/handle/handle.hpp>

namespace nxt::assets {

struct MeshTag;
struct TextureTag;
struct MaterialTag;
struct DatasetTag;

/// @brief CPU 메시 요청을 가리키는 세대 핸들이다.
using MeshHandle = nxt::core::handle::Handle<MeshTag>;

/// @brief CPU 이미지 요청을 가리키는 세대 핸들이다.
using TextureHandle = nxt::core::handle::Handle<TextureTag>;

/// @brief CPU 재질 서술을 가리키는 세대 핸들이다.
using MaterialHandle = nxt::core::handle::Handle<MaterialTag>;

/// @brief CPU 데이터셋 요청을 가리키는 세대 핸들이다.
using DatasetHandle = nxt::core::handle::Handle<DatasetTag>;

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

/**
 * @brief 애셋의 소유 수명이다.
 *
 * App은 공유 자원(앱 수명), Scene은 씬 전용 자원(씬 언로드 시 해제)이다.
 * 처음부터 범용 참조 카운팅은 두지 않고 명시적 소유만 둔다 (phase2.md 2-C2).
 */
enum class AssetOwnership : std::uint8_t {
    /// @brief 앱(엔진) 수명을 가진 공유 자원이다.
    App = 0,

    /// @brief 씬 수명을 가진 전용 자원이다. 씬 언로드시 해제 대상이다.
    Scene,
};

} // namespace nxt::assets
