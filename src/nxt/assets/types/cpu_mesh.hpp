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
    /// @brief 정점 노멀이다. NORMAL이 없는 메시에서는 만든 시점에 flat normal로 채운다.
    std::array<float, 3> normal{0.0f, 0.0f, 1.0f};
};

static_assert(sizeof(CpuVertex) == 32, "CpuVertex는 position + texCoord + normal 32바이트여야 한다.");

/// @brief 메시의 축 정렬 경계이다.
struct CpuBounds {
    std::array<float, 3> min{};
    std::array<float, 3> max{};
};

/// @brief glTF node 월드 변환의 단위 행렬이다. column-major.
inline constexpr std::array<float, 16> kCpuMeshIdentityTransform{
    1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
};

/**
 * @brief 파싱이 끝난 CPU 메시 데이터이다.
 *
 * AssetManager가 소유하며 CpuReady 상태에서만 resolve()로 접근할 수 있다.
 * indices가 비어 있으면 비인덱스 draw로 해석한다.
 *
 * transform은 이 메시를 참조한 노드의 월드 변환이며 column-major이다.
 * bounds는 transform 적용 전의 local AABB이다.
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

    /// @brief 정점·인덱스 버퍼가 차지하는 바이트 수이다. 소유량 로그·검증에 쓴다.
    [[nodiscard]]
    std::uint64_t byteSize() const noexcept {
        return (static_cast<std::uint64_t>(vertices.size()) * sizeof(CpuVertex)) +
               (static_cast<std::uint64_t>(indices.size()) * sizeof(std::uint32_t));
    }

    std::vector<CpuVertex> vertices;
    std::vector<std::uint32_t> indices;
    CpuBounds bounds{};
    std::array<float, 16> transform{kCpuMeshIdentityTransform};
};

} // namespace nxt::assets
