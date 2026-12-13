#include "texture_fixture_manifest.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <doctest/doctest.h>
#include <filesystem>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/gltf/gltf_texture.hpp>
#include <nxt/assets/loading/asset_manager.hpp>
#include <string>
#include <string_view>

namespace {

using nxt::assets::AssetManager;
using nxt::assets::AssetState;
using nxt::assets::CpuImage;
using nxt::assets::gltf::GltfLoadResult;
using nxt::assets::gltf::TextureLoadResult;
using nxt::assets::texture::TextureError;
using nxt::test::texture::FixtureRole;
using nxt::test::texture::kFixtures;

constexpr std::string_view kQuadPath = "fixtures/texture/uv_quad.gltf";
constexpr std::string_view kQuadDataUriPath = "fixtures/texture/uv_quad_data_uri.gltf";
constexpr std::string_view kQuadBufferViewPath = "fixtures/texture/uv_quad_buffer_view.glb";
constexpr std::string_view kQuadJpegPath = "fixtures/texture/uv_quad_jpeg.gltf";
constexpr std::string_view kCorruptPath = "fixtures/texture/corrupt_png.gltf";
constexpr std::string_view kMissingPath = "fixtures/texture/missing_image.gltf";

std::filesystem::path fixturesRoot() {
    return std::filesystem::path{NXT_FIXTURES_DIR};
}

TextureLoadResult loadTexture(std::string_view path) {
    return nxt::assets::gltf::loadGltfTexture(fixturesRoot(), path);
}

std::array<std::uint8_t, 4> pixelAt(const CpuImage& image, std::uint32_t x, std::uint32_t y) {
    const std::byte* pixel = image.rowData(y) + (static_cast<std::size_t>(x) * 4u);
    return {
        std::to_integer<std::uint8_t>(pixel[0]),
        std::to_integer<std::uint8_t>(pixel[1]),
        std::to_integer<std::uint8_t>(pixel[2]),
        std::to_integer<std::uint8_t>(pixel[3]),
    };
}

void checkPixel(const CpuImage& image, std::uint32_t x, std::uint32_t y, std::array<std::uint8_t, 4> expected,
                int tolerance = 0) {
    const auto actual = pixelAt(image, x, y);
    for (std::size_t channel = 0; channel < expected.size(); ++channel) {
        INFO("pixel=(" << x << "," << y << ") channel=" << channel);
        if (tolerance == 0) {
            CHECK(static_cast<int>(actual[channel]) == static_cast<int>(expected[channel]));
        } else {
            CHECK(std::abs(static_cast<int>(actual[channel]) - static_cast<int>(expected[channel])) <= tolerance);
        }
    }
}

bool isError(const TextureLoadResult& result, nxt::assets::texture::TextureError expected) {
    return static_cast<int>(result.error) == static_cast<int>(expected);
}

} // namespace

TEST_CASE("PNG fixture는 크기·행 순서·RGBA를 계약대로 디코딩한다") {
    const TextureLoadResult result = loadTexture(kQuadPath);
    REQUIRE_MESSAGE(result.ok(),
                    "error: " << nxt::assets::texture::toString(result.error) << " (" << result.detail << ")");

    const CpuImage& image = result.image;
    REQUIRE(image.width == 4u);
    REQUIRE(image.height == 2u);
    CHECK(static_cast<int>(image.format) == static_cast<int>(nxt::assets::texture::TexturePixelFormat::Rgba8Srgb));
    CHECK(image.rowPitch() == 16u);
    CHECK(image.byteSize() == 32u);
    CHECK(result.sourcePath == std::string{kQuadPath});
    CHECK(result.imageUri == "uv_grid.png");
    CHECK(result.texCoord == 0u);

    // 위쪽 행
    checkPixel(image, 0, 0, {255, 0, 0, 255});
    checkPixel(image, 1, 0, {0, 255, 0, 255});
    checkPixel(image, 2, 0, {0, 0, 255, 255});
    checkPixel(image, 3, 0, {255, 255, 0, 255});

    // 아래쪽 행
    checkPixel(image, 0, 1, {0, 255, 255, 255});
    checkPixel(image, 1, 1, {255, 0, 255, 255});
    checkPixel(image, 2, 1, {255, 255, 255, 255});
    checkPixel(image, 3, 1, {0, 0, 0, 255});
}

TEST_CASE("UV 원점은 top-left이고 fixture의 (0,0) 정점은 이미지 위쪽을 가리킨다") {
    using namespace nxt::assets::texture;

    CHECK(static_cast<int>(kTextureUvOrigin) == static_cast<int>(TextureUvOrigin::TopLeft));
    CHECK_FALSE(kTextureFlipVertically);

    const GltfLoadResult document = nxt::assets::gltf::loadGltfFile(fixturesRoot(), kQuadPath);
    REQUIRE_MESSAGE(document.ok(),
                    "error: " << nxt::assets::gltf::toString(document.error) << " (" << document.detail << ")");
    REQUIRE(document.image.has_value());

    const nxt::assets::CpuMesh& mesh = document.mesh;
    REQUIRE(mesh.vertexCount() == 4u);

    // 3번 정점은 (-1, +1) 위쪽이며 UV (0,0)이다.
    CHECK(mesh.vertices[3].position[1] == doctest::Approx(1.0f));
    CHECK(mesh.vertices[3].texCoord[0] == doctest::Approx(0.0f));
    CHECK(mesh.vertices[3].texCoord[1] == doctest::Approx(0.0f));

    // 0번 정점은 (-1, -1) 아래쪽이며 UV (0,1)이다.
    CHECK(mesh.vertices[0].position[1] == doctest::Approx(-1.0f));
    CHECK(mesh.vertices[0].texCoord[0] == doctest::Approx(0.0f));
    CHECK(mesh.vertices[0].texCoord[1] == doctest::Approx(1.0f));

    CHECK(document.image->texCoord == 0u);
    CHECK(static_cast<int>(document.image->storage) == static_cast<int>(TextureStorage::ExternalFile));
}

TEST_CASE("data URI와 GLB bufferView 이미지는 같은 픽셀을 만든다") {
    const TextureLoadResult baseline = loadTexture(kQuadPath);
    REQUIRE(baseline.ok());

    const std::array<std::string_view, 2> paths{kQuadDataUriPath, kQuadBufferViewPath};
    const std::array<nxt::assets::texture::TextureStorage, 2> storages{
        nxt::assets::texture::TextureStorage::DataUriBase64,
        nxt::assets::texture::TextureStorage::BufferView,
    };

    for (std::size_t index = 0; index < paths.size(); ++index) {
        INFO("fixture: " << paths[index]);

        const TextureLoadResult result = loadTexture(paths[index]);
        REQUIRE_MESSAGE(result.ok(),
                        "error: " << nxt::assets::texture::toString(result.error) << " (" << result.detail << ")");

        REQUIRE(result.image.width == baseline.image.width);
        REQUIRE(result.image.height == baseline.image.height);
        CHECK(result.image.pixels == baseline.image.pixels);

        const GltfLoadResult document = nxt::assets::gltf::loadGltfFile(fixturesRoot(), paths[index]);
        REQUIRE(document.ok());
        REQUIRE(document.image.has_value());
        CHECK(static_cast<int>(document.image->storage) == static_cast<int>(storages[index]));
    }
}

TEST_CASE("JPEG fixture는 8x8 사분면 색을 허용 오차 안에서 디코딩한다") {
    const TextureLoadResult result = loadTexture(kQuadJpegPath);
    REQUIRE_MESSAGE(result.ok(),
                    "error: " << nxt::assets::texture::toString(result.error) << " (" << result.detail << ")");

    REQUIRE(result.image.width == 8u);
    REQUIRE(result.image.height == 8u);
    CHECK(static_cast<int>(result.image.format) ==
          static_cast<int>(nxt::assets::texture::TexturePixelFormat::Rgba8Srgb));

    constexpr int kTolerance = 24;
    checkPixel(result.image, 2, 2, {220, 30, 30, 255}, kTolerance);
    checkPixel(result.image, 5, 2, {30, 200, 60, 255}, kTolerance);
    checkPixel(result.image, 2, 5, {40, 60, 210, 255}, kTolerance);
    checkPixel(result.image, 5, 5, {240, 240, 240, 255}, kTolerance);
}

TEST_CASE("fixture manifest의 입력은 기대 오류로 끝난다") {
    for (const auto& fixture : kFixtures) {
        if (fixture.role != FixtureRole::Input) {
            continue;
        }

        INFO("fixture: " << fixture.name << " (" << fixture.path << ")");

        const TextureLoadResult result = loadTexture(fixture.path);
        CHECK(isError(result, fixture.expectedError));

        if (fixture.expectedError == nxt::assets::texture::TextureError::None) {
            CHECK(result.ok());
            CHECK_FALSE(result.image.empty());
        } else {
            CHECK_FALSE(result.ok());
            CHECK_FALSE(result.detail.empty());
        }
    }
}

TEST_CASE("이미지 누락은 메시 로딩을 깨지 않고 텍스처 요청에서만 보고된다") {
    const GltfLoadResult document = nxt::assets::gltf::loadGltfFile(fixturesRoot(), kMissingPath);
    REQUIRE_MESSAGE(document.ok(), "메시 로딩이 이미지 누락으로 실패하면 안 된다");
    REQUIRE(document.image.has_value());
    CHECK(static_cast<int>(document.image->storage) ==
          static_cast<int>(nxt::assets::texture::TextureStorage::ExternalFile));
    CHECK(document.image->uri == "missing.png");

    const TextureLoadResult result = loadTexture(kMissingPath);
    CHECK(isError(result, nxt::assets::texture::TextureError::FileNotFound));
    CHECK(result.sourcePath == std::string{kMissingPath});
    CHECK(result.imageIndex == 0u);
}

TEST_CASE("텍스처 디코딩 상한은 픽셀 할당 전에 적용된다") {
    const TextureLoadResult result = loadTexture("fixtures/texture/oversized_png.gltf");
    CHECK(isError(result, nxt::assets::texture::TextureError::SizeLimitExceeded));
    CHECK(result.detail.find("dimension") != std::string::npos);
}

TEST_CASE("텍스처 요청 실패는 AssetManager의 원래 요청 핸들에 남는다") {
    AssetManager manager;

    const nxt::assets::TextureHandle handle = manager.request<CpuImage>(std::string{kCorruptPath});
    REQUIRE(handle.valid());
    CHECK(manager.path<CpuImage>(handle) == kCorruptPath);

    const auto queued = manager.state<CpuImage>(handle);
    REQUIRE(queued.has_value());
    CHECK(static_cast<int>(*queued) == static_cast<int>(AssetState::Queued));

    REQUIRE(manager.beginLoad<CpuImage>(handle));

    const TextureLoadResult result = loadTexture(kCorruptPath);
    REQUIRE_FALSE(result.ok());
    REQUIRE(manager.fail<CpuImage>(handle, result.error));

    const auto state = manager.state<CpuImage>(handle);
    REQUIRE(state.has_value());
    CHECK(static_cast<int>(*state) == static_cast<int>(AssetState::Failed));

    const auto error = manager.error<CpuImage>(handle);
    REQUIRE(error.has_value());
    CHECK(static_cast<int>(*error) == static_cast<int>(nxt::assets::texture::TextureError::MalformedImage));
    CHECK(manager.resolve<CpuImage>(handle) == nullptr);

    CHECK(manager.stats().liveTextureRequests == 1u);
    CHECK(manager.stats().cpuImages == 0u);
    CHECK(manager.stats().cpuImageBytes == 0u);

    REQUIRE(manager.unload<CpuImage>(handle));
    CHECK(manager.stats().liveTextureRequests == 0u);
    CHECK_FALSE(manager.state<CpuImage>(handle).has_value());
}

TEST_CASE("텍스처 완료는 CPU 이미지 바이트를 세고 unload에서 0으로 돌아간다") {
    AssetManager manager;

    const nxt::assets::TextureHandle handle = manager.request<CpuImage>(std::string{kQuadPath});
    REQUIRE(handle.valid());
    REQUIRE(manager.beginLoad<CpuImage>(handle));

    TextureLoadResult result = loadTexture(kQuadPath);
    REQUIRE(result.ok());
    const std::uint64_t expectedBytes = result.image.byteSize();
    REQUIRE(expectedBytes > 0);

    REQUIRE(manager.complete<CpuImage>(handle, std::move(result.image)));

    const auto state = manager.state<CpuImage>(handle);
    REQUIRE(state.has_value());
    CHECK(static_cast<int>(*state) == static_cast<int>(AssetState::CpuReady));

    const CpuImage* image = manager.resolve<CpuImage>(handle);
    REQUIRE(image != nullptr);
    CHECK(image->width == 4u);
    CHECK(image->height == 2u);

    CHECK(manager.stats().cpuImages == 1u);
    CHECK(manager.stats().cpuImageBytes == expectedBytes);

    REQUIRE(manager.unload<CpuImage>(handle));
    CHECK(manager.stats().cpuImages == 0u);
    CHECK(manager.stats().cpuImageBytes == 0u);
}
