#pragma once

#include <cstdint>
#include <nxt/core/handle/handle.hpp>

namespace nxt::renderer {

namespace handle = ::nxt::core::handle;

/// @brief GPU Mesh 핸들을 다른 핸들과 구분하는 태그이다.
struct GpuMeshTag;

/// @brief renderer가 소유한 GPU Mesh를 가리키는 세대 핸들이다.
using MeshHandle = handle::Handle<GpuMeshTag>;

/**
 * @brief 한 GPU Mesh에서 실제로 그릴 범위이다.
 *
 * 지금은 메시 전체를 그리지만, glTF primitive별 sub-range로 확장할 수 있게
 * 인덱스·정점 오프셋을 명시한다.
 */
struct MeshDrawRange {
    /// @brief 인덱스 버퍼에서 첫 인덱스이다.
    std::uint32_t firstIndex = 0;

    /// @brief 그릴 인덱스 수이다. 0이면 비인덱스 경로이다.
    std::uint32_t indexCount = 0;

    /// @brief 인덱스에 더할 정점 오프셋이다.
    std::uint32_t vertexOffset = 0;

    /// @brief 비인덱스 경로에서 첫 정점이다.
    std::uint32_t firstVertex = 0;

    /// @brief 비인덱스 경로에서 그릴 정점 수이다.
    std::uint32_t vertexCount = 0;

    [[nodiscard]]
    bool indexed() const noexcept {
        return indexCount > 0;
    }
};

} // namespace nxt::renderer
