#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nxt::assets {

/// @brief CPU 정점 하나이다. 2-A는 위치와 UV0만 보존한다.
struct CpuVertex {
    std::array<float, 3> position{};
    std::array<float, 2> texCoord{};
};

/// @brief 메시의 축 정렬 경계이다.
struct CpuBounds {
    std::array<float, 3> min{};
    std::array<float, 3> max{};
};

/**
 * @brief 파싱이 끝난 CPU 메시 데이터이다.
 *
 * AssetManager가 소유하며 CpuReady 상태에서만 resolve()로 접근할 수 있다.
 * indices가 비어 있으면 비인덱스 draw로 해석한다.
 *
 * 복사는 큰 버퍼를 조용히 복제하므로 금지하고 이동만 허용한다.
 */
struct CpuMesh {
    CpuMesh() = default;
    ~CpuMesh() = default;

    CpuMesh(const CpuMesh&) = delete;
    CpuMesh& operator=(const CpuMesh&) = delete;
    CpuMesh(CpuMesh&&) = default;
    CpuMesh& operator=(CpuMesh&&) = default;

    [[nodiscard]]
    bool indexed() const noexcept {
        return !indices.empty();
    }

    [[nodiscard]]
    std::size_t vertexCount() const noexcept {
        return vertices.size();
    }

    [[nodiscard]]
    std::size_t indexCount() const noexcept {
        return indices.size();
    }

    std::vector<CpuVertex> vertices;
    std::vector<std::uint32_t> indices;
    CpuBounds bounds{};
};

} // namespace nxt::assets
