#include "dataset_fixture_manifest.hpp"

#include <cstdint>
#include <cstdio>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/dataset/dataset_parser.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using nxt::assets::dataset::DatasetError;
using nxt::assets::dataset::DatasetErrorCategory;
using nxt::assets::dataset::DatasetErrorCode;
using nxt::test::dataset::kFixtures;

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

TEST_CASE("데이터셋 지원 표는 6-C1 범위만 허용한다") {
    using namespace nxt::assets::dataset;

    CHECK(isSupported(DatasetFormat::Raw3));
    CHECK(isSupported(DatasetFormat::Csv));
    CHECK(isSupported(DatasetScalarType::UInt8));
    CHECK(isSupported(DatasetScalarType::UInt16));
    CHECK(isSupported(DatasetScalarType::Int16));
    CHECK(isSupported(DatasetScalarType::Float32));
    CHECK(isSupported(DatasetAxisOrder::Xyz));
    CHECK(isSupported(DatasetCoordinateSystem::RightHandedYUp));

    using FormatInt = int;
    const auto raw = formatFromExtension(".raw");
    REQUIRE(raw.has_value());
    CHECK(static_cast<FormatInt>(*raw) == static_cast<FormatInt>(DatasetFormat::Raw3));
    const auto upperRaw = formatFromExtension(".RAW");
    REQUIRE(upperRaw.has_value());
    CHECK(static_cast<FormatInt>(*upperRaw) == static_cast<FormatInt>(DatasetFormat::Raw3));
    const auto csv = formatFromExtension(".csv");
    REQUIRE(csv.has_value());
    CHECK(static_cast<FormatInt>(*csv) == static_cast<FormatInt>(DatasetFormat::Csv));
    CHECK_FALSE(formatFromExtension(".obj").has_value());
    CHECK_FALSE(formatFromExtension("").has_value());
}

TEST_CASE("데이터셋 오류는 모든 값에 이름·범주·복구 가능 여부가 있다") {
    using namespace nxt::assets::dataset;

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(DatasetErrorCode::Count); ++index) {
        const auto code = static_cast<DatasetErrorCode>(index);
        INFO("error index: " << static_cast<int>(index));

        CHECK_FALSE(toString(code).empty());
        CHECK(std::string{toString(code)} != "unknown");
        if (code == DatasetErrorCode::None) {
            CHECK(static_cast<int>(categoryOf(code)) == static_cast<int>(DatasetErrorCategory::None));
            CHECK_FALSE(isRecoverable(code));
        } else {
            CHECK(static_cast<int>(categoryOf(code)) != static_cast<int>(DatasetErrorCategory::None));
            CHECK(static_cast<int>(categoryOf(code)) != static_cast<int>(DatasetErrorCategory::Count));
            CHECK(isRecoverable(code));
            CHECK(DatasetError{.code = code, .stage = DatasetStage::Parse}.recoverable());
            CHECK(std::string{DatasetError{.code = code}.messageKey()} == std::string{toString(code)});
        }
    }

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(DatasetErrorCategory::Count); ++index) {
        const auto category = static_cast<DatasetErrorCategory>(index);
        INFO("category index: " << static_cast<int>(index));
        CHECK(std::string{toString(category)} != "unknown");
    }

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(DatasetStage::Count); ++index) {
        const auto stage = static_cast<DatasetStage>(index);
        INFO("stage index: " << static_cast<int>(index));
        CHECK(std::string{toString(stage)} != "unknown");
    }
}

TEST_CASE("데이터셋 입력 상한은 6-C1 기준선을 고정한다") {
    using namespace nxt::assets::dataset;

    constexpr DatasetLimits limits = kDatasetLimits;
    CHECK(limits.maxFileBytes == 64ULL * 1024ULL * 1024ULL);
    CHECK(limits.maxDimension == 1024U);
    CHECK(limits.maxVoxels == 16ULL * 1024ULL * 1024ULL);
    CHECK(limits.maxDecodedBytes == 64ULL * 1024ULL * 1024ULL);
    CHECK(limits.maxHeaderBytes == 1024U);
    CHECK(limits.maxHeaderLines == 16U);
    CHECK(limits.maxFileBytes > 0);
    CHECK(limits.maxDimension > 0);
    CHECK(limits.maxVoxels > 0);
    CHECK(limits.maxDecodedBytes >= limits.maxVoxels * sizeof(float));
}

TEST_CASE("데이터셋 fixture 경로는 테스트 fixture 루트 기준 상대 경로다") {
    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);
        CHECK(fixture.path.starts_with("fixtures/dataset/"));
        CHECK(fixture.path.find("..") == std::string_view::npos);
        CHECK(fixture.path.find('\\') == std::string_view::npos);
        CHECK(fixture.path.front() != '/');
    }
}

TEST_CASE("데이터셋 fixture 이름과 경로는 중복되지 않는다") {
    for (std::size_t i = 0; i < std::size(kFixtures); ++i) {
        for (std::size_t j = i + 1; j < std::size(kFixtures); ++j) {
            CHECK(kFixtures[i].name != kFixtures[j].name);
            CHECK(kFixtures[i].path != kFixtures[j].path);
        }
    }
}

TEST_CASE("데이터셋 fixture 파일이 존재하고 해시가 manifest와 같다") {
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

TEST_CASE("데이터셋 fixture는 정상·형식·스키마·데이터·경로 누락을 모두 포함한다") {
    std::size_t valid = 0;
    std::size_t format = 0;
    std::size_t schema = 0;
    std::size_t data = 0;
    std::size_t missing = 0;

    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);
        CHECK(static_cast<int>(fixture.expectedError) != static_cast<int>(DatasetErrorCode::Count));

        if (!fixture.present) {
            CHECK(static_cast<int>(fixture.expectedError) == static_cast<int>(DatasetErrorCode::FileNotFound));
        }
        if (fixture.present && fixture.expectedError == DatasetErrorCode::None) {
            ++valid;
        }
        if (fixture.expectedError == DatasetErrorCode::FileNotFound) {
            ++missing;
        }

        const auto category = nxt::assets::dataset::categoryOf(fixture.expectedError);
        switch (category) {
            case DatasetErrorCategory::Format:
            case DatasetErrorCategory::Unsupported:
                ++format;
                break;
            case DatasetErrorCategory::Schema:
                ++schema;
                break;
            case DatasetErrorCategory::Data:
                ++data;
                break;
            default:
                break;
        }
    }

    CHECK(valid >= 5);
    CHECK(format >= 4);
    CHECK(schema >= 1);
    CHECK(data >= 6);
    CHECK(missing >= 1);
}

TEST_CASE("데이터셋 계약 문서에 fixture 경로·해시·오류가 기록되어 있다") {
    const auto docPath = docsRoot() / "assets" / "dataset-contract.md";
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
        if (fixture.expectedError != DatasetErrorCode::None) {
            CHECK(doc.find(std::string{nxt::assets::dataset::toString(fixture.expectedError)}) !=
                  std::string::npos);
        }
    }
}
