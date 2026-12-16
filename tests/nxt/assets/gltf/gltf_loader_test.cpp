#include "gltf_fixture_manifest.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using nxt::assets::CpuMesh;
using nxt::assets::CpuVertex;
using nxt::assets::gltf::GltfContainer;
using nxt::assets::gltf::GltfError;
using nxt::assets::gltf::GltfLimits;
using nxt::assets::gltf::parseGltf;
using nxt::assets::gltf::toString;
using nxt::test::gltf::FixtureRole;
using nxt::test::gltf::kFixtures;

constexpr std::string_view kIndexedPath = "fixtures/gltf/triangle_indexed.gltf";
constexpr std::string_view kEmbeddedPath = "fixtures/gltf/triangle_embedded.gltf";
constexpr std::string_view kGlbPath = "fixtures/gltf/triangle.glb";

std::filesystem::path fixturesRoot() {
    return std::filesystem::path{NXT_FIXTURES_DIR};
}

nxt::assets::gltf::GltfLoadResult loadFixture(std::string_view relativePath) {
    return nxt::assets::gltf::loadGltfFile(fixturesRoot(), relativePath);
}

std::vector<std::byte> readFixtureBytes(std::string_view relativePath) {
    const std::filesystem::path path = fixturesRoot() / std::filesystem::path{std::string{relativePath}};
    std::ifstream stream{path, std::ios::binary};
    if (!stream.is_open()) {
        return {};
    }

    const std::vector<char> chars{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    std::vector<std::byte> bytes(chars.size());
    std::memcpy(bytes.data(), chars.data(), chars.size());
    return bytes;
}

std::span<const std::byte> asBytes(std::string_view text) {
    return std::span<const std::byte>{reinterpret_cast<const std::byte*>(text.data()), text.size()};
}

bool isError(const nxt::assets::gltf::GltfLoadResult& result, GltfError expected) {
    return static_cast<int>(result.error) == static_cast<int>(expected);
}

void checkTriangleVertices(const CpuMesh& mesh) {
    REQUIRE(mesh.vertexCount() == 3);

    constexpr std::array<std::array<float, 3>, 3> positions{{
        {-0.5f, -0.5f, 0.0f},
        {0.5f, -0.5f, 0.0f},
        {0.0f, 0.5f, 0.0f},
    }};
    constexpr std::array<std::array<float, 2>, 3> texCoords{{
        {0.0f, 0.0f},
        {1.0f, 0.0f},
        {0.5f, 1.0f},
    }};

    for (std::size_t i = 0; i < positions.size(); ++i) {
        INFO("vertex: " << i);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            CHECK(mesh.vertices[i].position[axis] == doctest::Approx(positions[i][axis]));
        }
        for (std::size_t axis = 0; axis < 2; ++axis) {
            CHECK(mesh.vertices[i].texCoord[axis] == doctest::Approx(texCoords[i][axis]));
        }
    }
}

void checkTriangleBounds(const CpuMesh& mesh) {
    constexpr std::array<float, 3> expectedMin{-0.5f, -0.5f, 0.0f};
    constexpr std::array<float, 3> expectedMax{0.5f, 0.5f, 0.0f};

    for (std::size_t axis = 0; axis < 3; ++axis) {
        INFO("axis: " << axis);
        CHECK(mesh.bounds.min[axis] == doctest::Approx(expectedMin[axis]));
        CHECK(mesh.bounds.max[axis] == doctest::Approx(expectedMax[axis]));
    }
}

void checkIndexedTriangleIndices(const CpuMesh& mesh) {
    REQUIRE(mesh.indexCount() == 3);
    CHECK(mesh.indices[0] == 0u);
    CHECK(mesh.indices[1] == 1u);
    CHECK(mesh.indices[2] == 2u);
}

/// @brief NORMAL이 없는 fixture는 +Z flat normal로 채워져야 한다.
void checkFlatNormals(const CpuMesh& mesh) {
    for (std::size_t i = 0; i < mesh.vertexCount(); ++i) {
        INFO("vertex: " << i);
        CHECK(mesh.vertices[i].normal[0] == doctest::Approx(0.0f));
        CHECK(mesh.vertices[i].normal[1] == doctest::Approx(0.0f));
        CHECK(mesh.vertices[i].normal[2] == doctest::Approx(1.0f));
    }
}

} // namespace

TEST_CASE("정상 fixture는 정점·인덱스·UV·AABB·변환을 계약대로 만든다") {
    const std::array<std::string_view, 3> paths{kIndexedPath, kEmbeddedPath, kGlbPath};

    for (const std::string_view path : paths) {
        INFO("fixture: " << path);

        const nxt::assets::gltf::GltfLoadResult result = loadFixture(path);
        REQUIRE_MESSAGE(result.ok(), "error: " << toString(result.error) << " (" << result.detail << ")");

        const CpuMesh& mesh = result.mesh;
        checkTriangleVertices(mesh);
        checkTriangleBounds(mesh);
        checkFlatNormals(mesh);
        CHECK(mesh.transform == nxt::assets::kCpuMeshIdentityTransform);

        if (path == kEmbeddedPath) {
            CHECK_FALSE(mesh.indexed());
        } else {
            CHECK(mesh.indexed());
            checkIndexedTriangleIndices(mesh);
        }
    }
}

TEST_CASE("NORMAL fixture는 노멀을 그대로 보존한다") {
    const nxt::assets::gltf::GltfLoadResult result = loadFixture("fixtures/gltf/triangle_normal.gltf");
    REQUIRE_MESSAGE(result.ok(), "error: " << toString(result.error) << " (" << result.detail << ")");

    const CpuMesh& mesh = result.mesh;
    checkTriangleVertices(mesh);
    checkTriangleBounds(mesh);
    checkIndexedTriangleIndices(mesh);

    // 세 정점의 노멀을 서로 다른 축으로 두어, 순서·방향이 섞이면 바로 드러나게 한다.
    constexpr std::array<std::array<float, 3>, 3> normals{{
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
    }};
    for (std::size_t i = 0; i < normals.size(); ++i) {
        INFO("vertex: " << i);
        for (std::size_t axis = 0; axis < 3; ++axis) {
            CHECK(mesh.vertices[i].normal[axis] == doctest::Approx(normals[i][axis]));
        }
    }
}

TEST_CASE("fixture manifest의 입력은 기대 오류로 끝난다") {
    for (const auto& fixture : kFixtures) {
        if (fixture.role != FixtureRole::Input) {
            continue;
        }

        INFO("fixture: " << fixture.name << " (" << fixture.path << ")");

        const nxt::assets::gltf::GltfLoadResult result = loadFixture(fixture.path);
        CHECK(isError(result, fixture.expectedError));

        if (fixture.expectedError == GltfError::None) {
            CHECK(result.ok());
            CHECK_FALSE(result.mesh.vertices.empty());
        } else {
            CHECK_FALSE(result.ok());
            CHECK_FALSE(result.detail.empty());
        }
    }
}

TEST_CASE("파일 크기 상한은 컨테이너와 JSON 검사보다 먼저 적용된다") {
    std::array<std::byte, 8> bytes{};
    GltfLimits limits;
    limits.maxFileBytes = 4;

    const nxt::assets::gltf::GltfLoadResult result = parseGltf(GltfContainer::Gltf, bytes, limits);
    CHECK(isError(result, GltfError::FileTooLarge));
}

TEST_CASE("GLB가 아닌 바이트를 GLB로 요청하면 MalformedContainer로 끝난다") {
    std::array<std::byte, 12> bytes{};
    const nxt::assets::gltf::GltfLoadResult result = parseGltf(GltfContainer::Glb, bytes);
    CHECK(isError(result, GltfError::MalformedContainer));
}

TEST_CASE("메모리 파싱은 외부 버퍼 리더가 없으면 FileNotFound로 끝난다") {
    const std::vector<std::byte> bytes = readFixtureBytes(kIndexedPath);
    REQUIRE_FALSE(bytes.empty());

    const nxt::assets::gltf::GltfLoadResult result = parseGltf(GltfContainer::Gltf, bytes);
    CHECK(isError(result, GltfError::FileNotFound));
}

TEST_CASE("JSON 문법 오류는 MalformedJson, 1.x는 UnsupportedVersion으로 끝난다") {
    const nxt::assets::gltf::GltfLoadResult malformed = parseGltf(GltfContainer::Gltf, asBytes("{ \"asset\": "));
    CHECK(isError(malformed, GltfError::MalformedJson));

    const nxt::assets::gltf::GltfLoadResult legacy =
        parseGltf(GltfContainer::Gltf, asBytes(R"({"asset":{"version":"1.0"}})"));
    CHECK(isError(legacy, GltfError::UnsupportedVersion));
}

TEST_CASE("data URI 이외의 버퍼 스킴은 UnsupportedUriScheme으로 끝난다") {
    std::string json = R"({
  "asset": {"version": "2.0"},
  "scene": 0,
  "scenes": [{"nodes": [0]}],
  "nodes": [{"mesh": 0}],
  "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "mode": 4}]}],
  "buffers": [{"uri": "https://example.com/triangle.bin", "byteLength": 36}],
  "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 36}],
  "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}]
})";

    const nxt::assets::gltf::GltfLoadResult result = parseGltf(GltfContainer::Gltf, asBytes(json));
    CHECK(isError(result, GltfError::UnsupportedUriScheme));
}
