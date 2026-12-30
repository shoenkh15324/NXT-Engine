#pragma once

#include <cstdint>

namespace nxt::renderer::scene_pass_internal {

/// @brief per-vertex 정점 버퍼를 묶는 번호이다.
inline constexpr std::uint32_t kVertexBinding = 0;

/// @brief per-instance 인스턴스 버퍼 binding이다.
inline constexpr std::uint32_t kInstanceBinding = 1;

/// @brief 단위 삼각형의 정점 수이다. draw마다 이 수만큼 그린다.
inline constexpr std::uint32_t kUnitTriangleVertexCount = 3;

} // namespace nxt::renderer::scene_pass_internal
