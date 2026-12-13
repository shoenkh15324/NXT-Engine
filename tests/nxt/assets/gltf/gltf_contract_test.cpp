#include "gltf_fixture_manifest.hpp"

#include <cstdint>
#include <cstdio>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using nxt::assets::gltf::GltfError;
using nxt::assets::gltf::GltfErrorCategory;
using nxt::test::gltf::FixtureRole;
using nxt::test::gltf::kFixtures;

std::filesystem::path fixturesRoot() {
    return std::filesystem::path{NXT_FIXTURES_DIR};
}

std::filesystem::path docsRoot() {
    return std::filesystem::path{NXT_DOCS_DIR};
}

std::vector<char> readFile(const std::filesystem::path& path) {
    std::ifstream stream{path, std::ios::binary};
    if (!stream.is_open()) {
        return {};
    }
    return std::vector<char>{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
}

std::uint64_t fnv1a64(const std::vector<char>& bytes) {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const char byte : bytes) {
        hash ^= static_cast<std::uint8_t>(byte);
        hash *= 0x100000001B3ULL;
    }
    return hash;
}

std::string hex64(std::uint64_t value) {
    char buffer[19]{};
    std::snprintf(buffer, sizeof(buffer), "0x%016llx", static_cast<unsigned long long>(value));
    return std::string{buffer};
}

} // namespace

TEST_CASE("지원 표는 2-A 범위만 허용한다") {
    using namespace nxt::assets::gltf;

    CHECK(isSupported(GltfContainer::Gltf));
    CHECK(isSupported(GltfContainer::Glb));

    CHECK(isSupported(GltfBufferStorage::ExternalFile));
    CHECK(isSupported(GltfBufferStorage::DataUriBase64));
    CHECK(isSupported(GltfBufferStorage::GlbChunk));

    CHECK(isSupported(GltfIndexType::None));
    CHECK_FALSE(isSupported(GltfIndexType::UInt8));
    CHECK(isSupported(GltfIndexType::UInt16));
    CHECK(isSupported(GltfIndexType::UInt32));

    CHECK(isSupported(GltfAttribute::Position));
    CHECK(isSupported(GltfAttribute::TexCoord0));
    CHECK_FALSE(isSupported(GltfAttribute::Normal));
    CHECK_FALSE(isSupported(GltfAttribute::Tangent));
    CHECK_FALSE(isSupported(GltfAttribute::Color0));
    CHECK_FALSE(isSupported(GltfAttribute::Joints0));
    CHECK_FALSE(isSupported(GltfAttribute::Weights0));
    CHECK_FALSE(isSupported(GltfAttribute::Other));

    CHECK(isSupported(GltfPrimitiveMode::Triangles));
    CHECK_FALSE(isSupported(GltfPrimitiveMode::TriangleStrip));

    CHECK(isSupported(GltfNodeTransform::Identity));
    CHECK(isSupported(GltfNodeTransform::Trs));
    CHECK(isSupported(GltfNodeTransform::Matrix));
}

TEST_CASE("오류 분류는 모든 값에 이름과 범주가 있다.") {
    using namespace nxt::assets::gltf;

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(GltfError::Count); ++index) {
        const auto error = static_cast<GltfError>(index);
        const int errorIndex = static_cast<int>(index);
        INFO("error index: " << errorIndex);

        CHECK_FALSE(toString(error).empty());
        CHECK(std::string{toString(error)} != "unknown");
        if (error == GltfError::None) {
            CHECK(static_cast<int>(categoryOf(error)) == static_cast<int>(GltfErrorCategory::None));
        } else {
            CHECK(static_cast<int>(categoryOf(error)) != static_cast<int>(GltfErrorCategory::None));
            CHECK(static_cast<int>(categoryOf(error)) != static_cast<int>(GltfErrorCategory::Count));
        }
    }

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(GltfErrorCategory::Count); ++index) {
        const auto category = static_cast<GltfErrorCategory>(index);
        const int categoryIndex = static_cast<int>(index);
        INFO("category index: " << categoryIndex);

        CHECK_FALSE(toString(category).empty());
        CHECK(std::string{toString(category)} != "unknown");
    }
}

TEST_CASE("예산 상수는 60fps 예산과 업로드 상한을 고정한다") {
    using namespace nxt::assets::gltf;

    CHECK(kGltfLimits.maxFileBytes > 0);
    CHECK(kGltfLimits.maxVertices > 0);
    CHECK(kGltfLimits.maxIndices >= kGltfLimits.maxVertices);
    CHECK(kGltfLimits.maxNodes > 0);
    CHECK(kGltfLimits.maxPrimitivesPerMesh > 0);
    CHECK(kGltfLimits.maxExternalReferences > 0);

    CHECK(kGltfBudgets.frameP95Ms > 0.0);
    CHECK(kGltfBudgets.frameP95Ms < 16.67);
    CHECK(kGltfBudgets.loadingFrameP95Ms < 16.67);
    CHECK(kGltfBudgets.frameMaxMs < 33.34);
    CHECK(kGltfBudgets.frameP95Ms < kGltfBudgets.frameMaxMs);
    CHECK(kGltfBudgets.loadingFrameP95Ms <= kGltfBudgets.frameMaxMs);

    CHECK(kGltfBudgets.uploadBytesPerFrame > 0);
    CHECK(kGltfBudgets.uploadBytesPerFrame <= kGltfLimits.maxFileBytes);
    CHECK(kGltfBudgets.uploadsPerFrame >= 1);
    CHECK(kGltfBudgets.inFlightUploads >= kGltfBudgets.uploadsPerFrame);
    CHECK(kGltfBudgets.uploadCpuMsPerFrame > 0.0);

    CHECK(kGltfBudgets.parseP95Ms > 0.0);
    CHECK(kGltfBudgets.requestToCpuReadyP95Ms >= kGltfBudgets.parseP95Ms);
    CHECK(kGltfBudgets.inFlightRequests >= 1);
}

TEST_CASE("fixture 경로는 테스트 fixture 루트 기준 상대 경로다.") {
    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);

        CHECK(fixture.path.starts_with("fixtures/gltf/"));
        CHECK(fixture.path.find("..") == std::string_view::npos);
        CHECK(fixture.path.find('\\') == std::string_view::npos);
        CHECK(fixture.path.front() != '/');
    }
}

TEST_CASE("fixture 이름과 경로는 중복되지 않는다.") {
    for (std::size_t i = 0; i < std::size(kFixtures); ++i) {
        for (std::size_t j = i + 1; j < std::size(kFixtures); ++j) {
            CHECK(kFixtures[i].name != kFixtures[j].name);
            CHECK(kFixtures[i].path != kFixtures[j].path);
        }
    }
}

TEST_CASE("fixture 파일이 존재하고 해시가 manifest와 같다.") {
    const auto root = fixturesRoot();

    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.path);

        const auto path = root / std::string{fixture.path};
        CHECK(std::filesystem::exists(path) == fixture.present);
        if (!fixture.present) {
            continue;
        }

        REQUIRE(std::filesystem::is_regular_file(path));
        const auto bytes = readFile(path);
        REQUIRE_MESSAGE(!bytes.empty(), "파일을 읽을 수 없다: " << path.string());
        CHECK(fnv1a64(bytes) == fixture.fnv1a64);
    }
}

TEST_CASE("fixture는 정상·손상·지원 밖·경로 누락을 모두 포함한다.") {
    std::size_t valid = 0;
    std::size_t schemaOrContainer = 0;
    std::size_t unsupported = 0;
    std::size_t missing = 0;
    std::size_t budget = 0;

    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);

        CHECK(static_cast<int>(fixture.expectedError) != static_cast<int>(GltfError::Count));

        if (fixture.role == FixtureRole::SupportFile) {
            CHECK(fixture.present);
            CHECK(static_cast<int>(fixture.expectedError) == static_cast<int>(GltfError::None));
            continue;
        }

        if (!fixture.present) {
            CHECK(static_cast<int>(fixture.expectedError) == static_cast<int>(GltfError::FileNotFound));
        }

        if (fixture.present && fixture.expectedError == GltfError::None) {
            ++valid;
        }
        if (fixture.expectedError == GltfError::FileNotFound) {
            ++missing;
        }
        if (fixture.expectedError == GltfError::SizeLimitExceeded) {
            ++budget;
        }

        const auto category = nxt::assets::gltf::categoryOf(fixture.expectedError);
        if (category == GltfErrorCategory::Schema || category == GltfErrorCategory::Container) {
            ++schemaOrContainer;
        }
        if (category == GltfErrorCategory::Unsupported) {
            ++unsupported;
        }
    }

    CHECK(valid >= 3);
    CHECK(schemaOrContainer >= 2);
    CHECK(unsupported >= 4);
    CHECK(missing >= 2);
    CHECK(budget >= 1);
}

TEST_CASE("계약 문서에 fixture 경로와 해시가 기록되어 있다.") {
    const auto docPath = docsRoot() / "assets" / "gltf-input-contract.md";
    REQUIRE_MESSAGE(std::filesystem::exists(docPath), "계약 문서가 없다: " << docPath.string());

    const auto bytes = readFile(docPath);
    REQUIRE_MESSAGE(!bytes.empty(), "계약 문서를 읽을 수 없다: " << docPath.string());
    const std::string doc{bytes.begin(), bytes.end()};

    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);

        CHECK(doc.find(std::string{fixture.path}) != std::string::npos);
        if (fixture.present) {
            CHECK(doc.find(hex64(fixture.fnv1a64)) != std::string::npos);
        }
        if (fixture.expectedError != GltfError::None) {
            CHECK(doc.find(std::string{nxt::assets::gltf::toString(fixture.expectedError)}) != std::string::npos);
        }
    }
}
