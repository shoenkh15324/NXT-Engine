#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <vector>

namespace {

using nxt::renderer::MeshUploadData;
using nxt::renderer::MeshUploadError;
using nxt::renderer::planMeshUpload;

constexpr std::uint64_t kMiB = 1024ull * 1024ull;

} // namespace

TEST_CASE("renderer::mesh_upload plans an indexed upload") {
    const std::vector<std::byte> vertices(3 * nxt::renderer::kCpuVertexStride);
    const std::vector<std::uint32_t> indices{0, 1, 2};
    const MeshUploadData data{
        .vertices = vertices,
        .vertexStride = nxt::renderer::kCpuVertexStride,
        .indices = indices,
    };

    const auto plan = planMeshUpload(data, 4 * kMiB);

    REQUIRE(plan.ok());
    CHECK(plan.layout.indexed);
    CHECK(plan.layout.vertexBytes == 60);
    CHECK(plan.layout.indexBytes == 12);
    CHECK(plan.layout.indexOffset == 60);
    CHECK(plan.layout.stagingBytes == 72);
    CHECK(plan.layout.vertexCount == 3);
    CHECK(plan.layout.indexCount == 3);
}

TEST_CASE("renderer::mesh_upload plans a non-indexed upload") {
    const std::vector<std::byte> vertices(6 * nxt::renderer::kCpuVertexStride);
    const MeshUploadData data{
        .vertices = vertices,
        .vertexStride = nxt::renderer::kCpuVertexStride,
    };

    const auto plan = planMeshUpload(data, 4 * kMiB);

    REQUIRE(plan.ok());
    CHECK_FALSE(plan.layout.indexed);
    CHECK(plan.layout.vertexBytes == 120);
    CHECK(plan.layout.indexBytes == 0);
    CHECK(plan.layout.stagingBytes == 120);
    CHECK(plan.layout.indexCount == 0);
}

TEST_CASE("renderer::mesh_upload rejects a zero stride") {
    const std::vector<std::byte> vertices(60);
    const auto plan = planMeshUpload(MeshUploadData{.vertices = vertices, .vertexStride = 0}, 4 * kMiB);
    CHECK(plan.error == MeshUploadError::InvalidStride);
}

TEST_CASE("renderer::mesh_upload rejects an unaligned stride") {
    const std::vector<std::byte> vertices(54);
    const auto plan = planMeshUpload(MeshUploadData{.vertices = vertices, .vertexStride = 18}, 4 * kMiB);
    CHECK(plan.error == MeshUploadError::InvalidStride);
}

TEST_CASE("renderer::mesh_upload rejects empty vertices") {
    const MeshUploadData data{.vertices = {}, .vertexStride = nxt::renderer::kCpuVertexStride};
    const auto plan = planMeshUpload(data, 4 * kMiB);
    CHECK(plan.error == MeshUploadError::EmptyVertices);
}

TEST_CASE("renderer::mesh_upload rejects a partial vertex") {
    const std::vector<std::byte> vertices((3 * nxt::renderer::kCpuVertexStride) + 1);
    const auto plan =
        planMeshUpload(MeshUploadData{.vertices = vertices, .vertexStride = nxt::renderer::kCpuVertexStride}, 4 * kMiB);
    CHECK(plan.error == MeshUploadError::VertexSizeMismatch);
}

TEST_CASE("renderer::mesh_upload rejects bytes over the limit") {
    const std::vector<std::byte> vertices(3 * nxt::renderer::kCpuVertexStride);
    const std::vector<std::uint32_t> indices{0, 1, 2};
    const MeshUploadData data{
        .vertices = vertices,
        .vertexStride = nxt::renderer::kCpuVertexStride,
        .indices = indices,
    };

    const auto plan = planMeshUpload(data, 71);
    CHECK(plan.error == MeshUploadError::ByteLimitExceeded);
}
