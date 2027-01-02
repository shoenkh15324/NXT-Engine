#include "dataset_fixture_manifest.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nxt/assets/dataset/dataset_parser.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using nxt::assets::dataset::DatasetErrorCode;
using nxt::assets::dataset::DatasetFormat;
using nxt::assets::dataset::DatasetLimits;
using nxt::assets::dataset::DatasetMetadata;
using nxt::assets::dataset::DatasetParseResult;
using nxt::assets::dataset::DatasetScalarType;
using nxt::test::dataset::kFixtures;

std::filesystem::path fixturesRoot() {
    return std::filesystem::path{NXT_FIXTURES_DIR};
}

std::filesystem::path fixturePath(std::string_view relative) {
    return fixturesRoot() / std::string{relative};
}

std::vector<std::byte> readBytes(const std::filesystem::path& path) {
    std::ifstream stream{path, std::ios::binary};
    if (!stream.is_open()) {
        return {};
    }
    const std::vector<char> chars{std::istreambuf_iterator<char>{stream}, std::istreambuf_iterator<char>{}};
    std::vector<std::byte> bytes;
    bytes.reserve(chars.size());
    for (const char value : chars) {
        bytes.push_back(static_cast<std::byte>(static_cast<std::uint8_t>(value)));
    }
    return bytes;
}

DatasetParseResult parseText(DatasetFormat format, std::string_view text, const DatasetLimits& limits = {},
                             std::filesystem::path sourcePath = {}) {
    std::vector<std::byte> bytes(text.size());
    if (!text.empty()) {
        std::memcpy(bytes.data(), text.data(), text.size());
    }
    return nxt::assets::dataset::parseDataset(format, bytes, limits, std::move(sourcePath));
}

void checkError(const DatasetParseResult& result, DatasetErrorCode expected) {
    INFO("detail: " << result.detail);
    REQUIRE_FALSE(result.ok());
    CHECK(static_cast<int>(result.error.code) == static_cast<int>(expected));
    CHECK(static_cast<int>(result.error.stage) ==
          static_cast<int>(nxt::assets::dataset::DatasetStage::Parse));
    CHECK_FALSE(result.error.ok());
    CHECK(result.error.recoverable());
    CHECK(std::string{result.error.messageKey()} ==
          std::string{nxt::assets::dataset::toString(expected)});
    CHECK_FALSE(result.detail.empty());
    CHECK(result.dataset.empty());
    CHECK(result.dataset.samples.empty());
}

} // namespace

TEST_CASE("정상 CSV fixture는 메타데이터와 x-fastest 샘플을 만든다") {
    const auto path = fixturePath("fixtures/dataset/scalar_4x3x2.csv");
    const DatasetParseResult result = nxt::assets::dataset::loadDatasetFile(path);
    INFO("detail: " << result.detail);
    REQUIRE(result.ok());

    const DatasetMetadata& metadata = result.dataset.metadata;
    CHECK(metadata.sourcePath == path);
    CHECK(static_cast<int>(metadata.format) == static_cast<int>(DatasetFormat::Csv));
    CHECK(metadata.dims == std::array<std::uint32_t, 3>{4u, 3u, 2u});
    CHECK(static_cast<int>(metadata.scalarType) == static_cast<int>(DatasetScalarType::Float32));
    CHECK(metadata.channels == 1u);
    CHECK(metadata.valueMin == doctest::Approx(0.0f));
    CHECK(metadata.valueMax == doctest::Approx(23.0f));
    CHECK(metadata.valueSpan() == doctest::Approx(23.0f));
    CHECK(metadata.voxelSpacing == std::array<float, 3>{0.5f, 0.5f, 1.0f});
    CHECK(metadata.unit == "m");
    CHECK(static_cast<int>(metadata.axisOrder) ==
          static_cast<int>(nxt::assets::dataset::DatasetAxisOrder::Xyz));
    CHECK(static_cast<int>(metadata.coordinateSystem) ==
          static_cast<int>(nxt::assets::dataset::DatasetCoordinateSystem::RightHandedYUp));
    CHECK(metadata.recommendedTransfer == "blue-red");
    CHECK(metadata.formatVersion == 1u);
    CHECK(metadata.fileBytes == 168u);
    CHECK(metadata.contentHash == 0xc2481a7a447c86b4ULL);
    CHECK(metadata.voxelCount() == 24u);
    CHECK(result.dataset.byteSize() == 24u * sizeof(float));

    REQUIRE(result.dataset.samples.size() == 24u);
    for (std::size_t index = 0; index < result.dataset.samples.size(); ++index) {
        CHECK(result.dataset.samples[index] == doctest::Approx(static_cast<float>(index)));
    }
}

TEST_CASE("정상 raw fixture는 네 스칼라 타입을 리틀엔디언으로 디코딩한다") {
    {
        const DatasetParseResult result =
            nxt::assets::dataset::loadDatasetFile(fixturePath("fixtures/dataset/scalar_3x2x2_uint16.raw"));
        INFO("detail: " << result.detail);
        REQUIRE(result.ok());

        const DatasetMetadata& metadata = result.dataset.metadata;
        CHECK(static_cast<int>(metadata.format) == static_cast<int>(DatasetFormat::Raw3));
        CHECK(metadata.dims == std::array<std::uint32_t, 3>{3u, 2u, 2u});
        CHECK(static_cast<int>(metadata.scalarType) == static_cast<int>(DatasetScalarType::UInt16));
        CHECK(metadata.valueMin == doctest::Approx(0.0f));
        CHECK(metadata.valueMax == doctest::Approx(11.0f));
        CHECK(metadata.voxelSpacing == std::array<float, 3>{1.0f, 1.0f, 1.0f});
        CHECK(metadata.unit.empty());
        CHECK(metadata.recommendedTransfer == "blue-red");
        CHECK(metadata.fileBytes == 76u);
        CHECK(metadata.contentHash == 0x0c7a9c373860b6f7ULL);

        REQUIRE(result.dataset.samples.size() == 12u);
        for (std::size_t index = 0; index < result.dataset.samples.size(); ++index) {
            CHECK(result.dataset.samples[index] == doctest::Approx(static_cast<float>(index)));
        }
    }
    {
        const DatasetParseResult result =
            nxt::assets::dataset::loadDatasetFile(fixturePath("fixtures/dataset/scalar_2x2x2_float32.raw"));
        INFO("detail: " << result.detail);
        REQUIRE(result.ok());

        const DatasetMetadata& metadata = result.dataset.metadata;
        CHECK(static_cast<int>(metadata.scalarType) == static_cast<int>(DatasetScalarType::Float32));
        CHECK(metadata.valueMin == doctest::Approx(-1.0f));
        CHECK(metadata.valueMax == doctest::Approx(2.5f));
        CHECK(metadata.voxelSpacing == std::array<float, 3>{1.0f, 1.0f, 1.0f});
        CHECK(metadata.fileBytes == 99u);
        CHECK(metadata.contentHash == 0xc0cca2570eea16f6ULL);

        const std::array<float, 8> expected{-1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 1.5f, 2.0f, 2.5f};
        REQUIRE(result.dataset.samples.size() == expected.size());
        for (std::size_t index = 0; index < expected.size(); ++index) {
            CHECK(result.dataset.samples[index] == doctest::Approx(expected[index]));
        }
    }
    {
        const DatasetParseResult result =
            nxt::assets::dataset::loadDatasetFile(fixturePath("fixtures/dataset/scalar_2x2x2_int16.raw"));
        INFO("detail: " << result.detail);
        REQUIRE(result.ok());

        const DatasetMetadata& metadata = result.dataset.metadata;
        CHECK(static_cast<int>(metadata.scalarType) == static_cast<int>(DatasetScalarType::Int16));
        CHECK(metadata.unit == "K");
        CHECK(metadata.valueMin == doctest::Approx(-100.0f));
        CHECK(metadata.valueMax == doctest::Approx(250.0f));
        CHECK(metadata.fileBytes == 74u);
        CHECK(metadata.contentHash == 0x3c7bdb0b8c4fd2e1ULL);

        const std::array<float, 8> expected{-100.0f, -50.0f, 0.0f, 50.0f, 100.0f, 150.0f, 200.0f, 250.0f};
        REQUIRE(result.dataset.samples.size() == expected.size());
        for (std::size_t index = 0; index < expected.size(); ++index) {
            CHECK(result.dataset.samples[index] == doctest::Approx(expected[index]));
        }
    }
    {
        const DatasetParseResult result =
            nxt::assets::dataset::loadDatasetFile(fixturePath("fixtures/dataset/scalar_2x2x2_uint8.raw"));
        INFO("detail: " << result.detail);
        REQUIRE(result.ok());

        const DatasetMetadata& metadata = result.dataset.metadata;
        CHECK(static_cast<int>(metadata.scalarType) == static_cast<int>(DatasetScalarType::UInt8));
        CHECK(metadata.valueMin == doctest::Approx(1.0f));
        CHECK(metadata.valueMax == doctest::Approx(8.0f));
        CHECK(metadata.fileBytes == 59u);
        CHECK(metadata.contentHash == 0xeaff38a333420ca1ULL);

        REQUIRE(result.dataset.samples.size() == 8u);
        for (std::size_t index = 0; index < result.dataset.samples.size(); ++index) {
            CHECK(result.dataset.samples[index] == doctest::Approx(static_cast<float>(index + 1)));
        }
    }
}

TEST_CASE("fixture 오류는 manifest의 기대 코드와 구조적 오류를 만든다") {
    for (const auto& fixture : kFixtures) {
        if (fixture.expectedError == DatasetErrorCode::None) {
            continue;
        }

        INFO("fixture: " << fixture.name << " (" << fixture.path << ")");
        const DatasetParseResult result = nxt::assets::dataset::loadDatasetFile(fixturePath(fixture.path));
        checkError(result, fixture.expectedError);
    }
}

TEST_CASE("같은 데이터셋 바이트는 항상 같은 메타데이터와 샘플을 만든다") {
    const std::filesystem::path path = fixturePath("fixtures/dataset/scalar_4x3x2.csv");
    const std::vector<std::byte> bytes = readBytes(path);
    REQUIRE(!bytes.empty());

    const DatasetParseResult first =
        nxt::assets::dataset::parseDataset(DatasetFormat::Csv, bytes, nxt::assets::dataset::kDatasetLimits,
                                           "fixed/scalar_4x3x2.csv");
    const DatasetParseResult second =
        nxt::assets::dataset::parseDataset(DatasetFormat::Csv, bytes, nxt::assets::dataset::kDatasetLimits,
                                           "fixed/scalar_4x3x2.csv");
    INFO("detail: " << first.detail);
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    CHECK(first.dataset.metadata == second.dataset.metadata);
    CHECK(first.dataset.samples == second.dataset.samples);

    const DatasetParseResult raw = nxt::assets::dataset::loadDatasetFile(path);
    REQUIRE(raw.ok());
    CHECK(raw.dataset.metadata.fileBytes == static_cast<std::uint64_t>(bytes.size()));
    CHECK(raw.dataset.metadata.contentHash == 0xc2481a7a447c86b4ULL);
}

TEST_CASE("헤더와 페이로드 검증은 첫 오류 하나만 보고한다") {
    using namespace nxt::assets::dataset;

    checkError(parseText(DatasetFormat::Raw3, ""), DatasetErrorCode::MalformedHeader);
    checkError(parseText(DatasetFormat::Raw3, "nxt-dataset 1\nformat=raw3\ndims=1,1,1\nscalar=uint8\n"),
               DatasetErrorCode::MalformedHeader);
    {
        const DatasetParseResult valid =
            parseText(DatasetFormat::Raw3, "nxt-dataset 1\nformat=raw3\ndims=1,1,1\nscalar=uint8\n\n\x01");
        INFO("detail: " << valid.detail);
        REQUIRE(valid.ok());
        REQUIRE(valid.dataset.samples.size() == 1u);
        CHECK(valid.dataset.samples[0] == doctest::Approx(1.0f));
    }
    checkError(parseText(DatasetFormat::Raw3,
                         "nxt-dataset 1\nformat=raw3\ndims=1,1,1\nscalar=uint8\nunknown=1\n\n\x01"),
               DatasetErrorCode::MalformedHeader);
    checkError(parseText(DatasetFormat::Raw3,
                         "nxt-dataset 1\nformat=raw3\nformat=raw3\ndims=1,1,1\nscalar=uint8\n\n\x01"),
               DatasetErrorCode::MalformedHeader);
    checkError(parseText(DatasetFormat::Raw3,
                         "nxt-dataset 1\nformat=csv\ndims=1,1,1\nscalar=uint8\n\n1\n"),
               DatasetErrorCode::UnsupportedFormat);
    checkError(parseText(DatasetFormat::Raw3,
                         "nxt-dataset 1\nformat=raw3\ndims=1,1,1\nscalar=uint8\n\n"),
               DatasetErrorCode::DimensionMismatch);
    checkError(parseText(DatasetFormat::Csv,
                         "nxt-dataset 1\nformat=csv\ndims=1,1,1\nscalar=uint8\n\n256\n"),
               DatasetErrorCode::MalformedValue);
    checkError(parseText(DatasetFormat::Csv,
                         "nxt-dataset 1\nformat=csv\ndims=1,1,1\nscalar=float32\n\n1e999\n"),
               DatasetErrorCode::NonFiniteValue);
}

TEST_CASE("데이터셋 상한 초과는 예산·차원 오류로 실패한다") {
    using namespace nxt::assets::dataset;

    const std::vector<std::byte> bytes = readBytes(fixturePath("fixtures/dataset/scalar_2x2x2_uint8.raw"));
    REQUIRE(!bytes.empty());

    {
        DatasetLimits limits;
        limits.maxFileBytes = bytes.size() - 1u;
        const DatasetParseResult result = parseDataset(DatasetFormat::Raw3, bytes, limits);
        checkError(result, DatasetErrorCode::FileTooLarge);
    }
    {
        DatasetLimits limits;
        limits.maxDimension = 1u;
        const DatasetParseResult result = parseDataset(DatasetFormat::Raw3, bytes, limits);
        checkError(result, DatasetErrorCode::InvalidDimensions);
    }
    {
        DatasetLimits limits;
        limits.maxVoxels = 4u;
        const DatasetParseResult result = parseDataset(DatasetFormat::Raw3, bytes, limits);
        checkError(result, DatasetErrorCode::MemoryLimitExceeded);
    }
    {
        DatasetLimits limits;
        limits.maxDecodedBytes = 16u;
        const DatasetParseResult result = parseDataset(DatasetFormat::Raw3, bytes, limits);
        checkError(result, DatasetErrorCode::MemoryLimitExceeded);
    }
    {
        DatasetLimits limits;
        limits.maxHeaderLines = 3u;
        const DatasetParseResult result = parseDataset(DatasetFormat::Raw3, bytes, limits);
        checkError(result, DatasetErrorCode::MalformedHeader);
    }
    {
        DatasetLimits limits;
        limits.maxHeaderBytes = 10u;
        const DatasetParseResult result = parseDataset(DatasetFormat::Raw3, bytes, limits);
        checkError(result, DatasetErrorCode::MalformedHeader);
    }
    {
        DatasetLimits limits;
        limits.maxFileBytes = 16u;
        const DatasetParseResult result =
            loadDatasetFile(fixturePath("fixtures/dataset/scalar_2x2x2_uint8.raw"), limits);
        checkError(result, DatasetErrorCode::FileTooLarge);
    }
}

TEST_CASE("지원하지 않는 확장자와 존재하지 않는 경로는 읽기 전에 실패한다") {
    using namespace nxt::assets::dataset;

    {
        const DatasetParseResult result = loadDatasetFile(fixturePath("fixtures/dataset/missing_dataset.obj"));
        checkError(result, DatasetErrorCode::UnsupportedFormat);
    }
    {
        const DatasetParseResult result = loadDatasetFile(fixturePath("fixtures/dataset/missing_dataset.raw"));
        checkError(result, DatasetErrorCode::FileNotFound);
    }
}
