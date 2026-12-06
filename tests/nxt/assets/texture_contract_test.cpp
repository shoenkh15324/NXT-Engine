#include "texture_fixture_manifest.hpp"

#include <cstdint>
#include <cstdio>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <nxt/assets/texture/texture_contract.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace {

using nxt::assets::texture::TextureError;
using nxt::assets::texture::TextureErrorCategory;
using nxt::test::texture::FixtureRole;
using nxt::test::texture::kFixtures;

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

TEST_CASE("텍스처 지원 표는 PNG/JPEG와 세 가지 저장 위치만 허용한다") {
    using namespace nxt::assets::texture;

    CHECK(isSupported(TextureFileFormat::Png));
    CHECK(isSupported(TextureFileFormat::Jpeg));

    CHECK(isSupported(TextureStorage::ExternalFile));
    CHECK(isSupported(TextureStorage::DataUriBase64));
    CHECK(isSupported(TextureStorage::BufferView));

    CHECK(isSupported(TextureColorSpace::Srgb));
    CHECK(isSupported(TextureColorSpace::Linear));

    CHECK(kTextureChannels == 4u);
    CHECK(kBaseColorTexCoord == 0u);
    CHECK(kTextureUvOrigin == TextureUvOrigin::TopLeft);
    CHECK_FALSE(kTextureFlipVertically);
}

TEST_CASE("텍스처 오류 분류는 모든 값에 이름과 범주가 있다") {
    using namespace nxt::assets::texture;

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(TextureError::Count); ++index) {
        const auto error = static_cast<TextureError>(index);
        const int errorIndex = static_cast<int>(index);
        INFO("error index: " << errorIndex);

        CHECK_FALSE(toString(error).empty());
        CHECK(std::string{toString(error)} != "unknown");
        if (error == TextureError::None) {
            CHECK(static_cast<int>(categoryOf(error)) == static_cast<int>(TextureErrorCategory::None));
        } else {
            CHECK(static_cast<int>(categoryOf(error)) != static_cast<int>(TextureErrorCategory::None));
            CHECK(static_cast<int>(categoryOf(error)) != static_cast<int>(TextureErrorCategory::Count));
        }
    }

    for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(TextureErrorCategory::Count); ++index) {
        const auto category = static_cast<TextureErrorCategory>(index);
        INFO("category index: " << static_cast<int>(index));

        CHECK_FALSE(toString(category).empty());
        CHECK(std::string{toString(category)} != "unknown");
    }
}

TEST_CASE("텍스처 상한은 디코딩 바이트와 픽셀 예산을 함께 고정한다") {
    using namespace nxt::assets::texture;

    CHECK(kTextureLimits.maxFileBytes > 0);
    CHECK(kTextureLimits.maxDimension >= 1024u);
    CHECK(kTextureLimits.maxPixels > 0);
    CHECK(kTextureLimits.maxPixels == static_cast<std::uint64_t>(kTextureLimits.maxDimension) *
                                          static_cast<std::uint64_t>(kTextureLimits.maxDimension));
    CHECK(kTextureLimits.maxDecodedBytes == kTextureLimits.maxPixels * kTextureChannels);
    CHECK(kTextureLimits.maxDecodedBytes <= kTextureLimits.maxFileBytes * 8u);
    CHECK(kTextureLimits.maxImagesPerDocument > 0);
}

TEST_CASE("fixture 경로는 테스트 fixture 루트 기준 상대 경로다") {
    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);

        CHECK(fixture.path.starts_with("fixtures/texture/"));
        CHECK(fixture.path.find("..") == std::string_view::npos);
        CHECK(fixture.path.find('\\') == std::string_view::npos);
        CHECK(fixture.path.front() != '/');
    }
}

TEST_CASE("fixture 이름과 경로는 중복되지 않는다") {
    for (std::size_t i = 0; i < std::size(kFixtures); ++i) {
        for (std::size_t j = i + 1; j < std::size(kFixtures); ++j) {
            CHECK(kFixtures[i].name != kFixtures[j].name);
            CHECK(kFixtures[i].path != kFixtures[j].path);
        }
    }
}

TEST_CASE("fixture 파일이 존재하고 해시가 manifest와 같다") {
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

TEST_CASE("fixture는 정상·손상·미지원·누락·대체 정책을 모두 포함한다") {
    std::size_t valid = 0;
    std::size_t malformed = 0;
    std::size_t unsupported = 0;
    std::size_t missing = 0;
    std::size_t budget = 0;
    std::size_t fallback = 0;

    for (const auto& fixture : kFixtures) {
        INFO("fixture: " << fixture.name);

        CHECK(static_cast<int>(fixture.expectedError) != static_cast<int>(TextureError::Count));

        if (fixture.role == FixtureRole::SupportFile) {
            CHECK(fixture.present);
            CHECK(static_cast<int>(fixture.expectedError) == static_cast<int>(TextureError::None));
            continue;
        }

        if (fixture.present && fixture.expectedError == TextureError::None) {
            ++valid;
        }
        if (fixture.expectedError == TextureError::MalformedImage) {
            ++malformed;
        }
        if (fixture.expectedError == TextureError::UnsupportedFormat) {
            ++unsupported;
        }
        if (fixture.expectedError == TextureError::FileNotFound) {
            ++missing;
        }
        if (fixture.expectedError == TextureError::SizeLimitExceeded) {
            ++budget;
        }
        if (fixture.expectedError == TextureError::NoTextureReference) {
            ++fallback;
        }
    }

    CHECK(valid >= 4);
    CHECK(malformed >= 1);
    CHECK(unsupported >= 2);
    CHECK(missing >= 1);
    CHECK(budget >= 1);
    CHECK(fallback >= 1);
}

TEST_CASE("텍스처 계약 문서에 fixture 경로와 해시가 기록되어 있다") {
    const auto docPath = docsRoot() / "assets" / "texture-contract.md";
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
        if (fixture.expectedError != TextureError::None) {
            CHECK(doc.find(std::string{nxt::assets::texture::toString(fixture.expectedError)}) != std::string::npos);
        }
    }
}
