#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <vector>

namespace {

using nxt::graphics::rhi::Format;
using nxt::renderer::kBaseColorTextureFormat;
using nxt::renderer::mipExtent;
using nxt::renderer::mipLevelCount;
using nxt::renderer::planTextureUpload;
using nxt::renderer::TextureUploadData;
using nxt::renderer::TextureUploadError;

constexpr std::uint64_t kMiB = 1024ull * 1024ull;

} // namespace

TEST_CASE("computes mip level counts") {
    CHECK(mipLevelCount(1, 1) == 1);
    CHECK(mipLevelCount(2, 2) == 2);
    CHECK(mipLevelCount(4, 2) == 3);
    CHECK(mipLevelCount(3, 5) == 3);
    CHECK(mipLevelCount(2048, 2048) == 12);
}

TEST_CASE("computes mip extents") {
    CHECK(mipExtent(4, 0) == 4);
    CHECK(mipExtent(4, 1) == 2);
    CHECK(mipExtent(4, 2) == 1);
    CHECK(mipExtent(4, 3) == 1);
    CHECK(mipExtent(3, 1) == 1);
}

TEST_CASE("plans a base color texture mip chain") {
    const std::vector<std::byte> pixels(4u * 2u * 4u);
    const TextureUploadData data{
        .pixels = pixels,
        .width = 4,
        .height = 2,
    };

    const auto plan = planTextureUpload(data, 4 * kMiB);

    REQUIRE(plan.ok());
    CHECK(plan.width == 4);
    CHECK(plan.height == 2);
    CHECK(plan.mipLevels == 3);
    CHECK(plan.mip0Bytes == 32);
    CHECK(plan.stagingBytes == 32);
    // 4x2(32) + 2x1(8) + 1x1(4)
    CHECK(plan.gpuBytes == 44);
}

TEST_CASE("accepts the linear RGBA8 format") {
    const std::vector<std::byte> pixels(2u * 2u * 4u);
    const TextureUploadData data{
        .pixels = pixels,
        .width = 2,
        .height = 2,
        .format = Format::R8G8B8A8Unorm,
    };

    CHECK(planTextureUpload(data, 4 * kMiB).ok());
}

TEST_CASE("rejects a zero extent") {
    const std::vector<std::byte> pixels(4);
    const TextureUploadData data{
        .pixels = pixels,
        .width = 0,
        .height = 1,
    };

    CHECK(planTextureUpload(data, 4 * kMiB).error == TextureUploadError::InvalidExtent);
}

TEST_CASE("rejects empty pixels") {
    const TextureUploadData data{
        .pixels = {},
        .width = 1,
        .height = 1,
    };

    CHECK(planTextureUpload(data, 4 * kMiB).error == TextureUploadError::EmptyPixels);
}

TEST_CASE("rejects an unsupported format") {
    const std::vector<std::byte> pixels(4);
    const TextureUploadData data{
        .pixels = pixels,
        .width = 1,
        .height = 1,
        .format = Format::B8G8R8A8Srgb,
    };

    CHECK(planTextureUpload(data, 4 * kMiB).error == TextureUploadError::UnsupportedFormat);
}

TEST_CASE("rejects a pixel size mismatch") {
    const std::vector<std::byte> pixels(15);
    const TextureUploadData data{
        .pixels = pixels,
        .width = 2,
        .height = 2,
    };

    CHECK(planTextureUpload(data, 4 * kMiB).error == TextureUploadError::PixelSizeMismatch);
}

TEST_CASE("rejects staging over the byte limit") {
    const std::vector<std::byte> pixels(2u * 2u * 4u);
    const TextureUploadData data{
        .pixels = pixels,
        .width = 2,
        .height = 2,
        .format = kBaseColorTextureFormat,
    };

    CHECK(planTextureUpload(data, 15).error == TextureUploadError::ByteLimitExceeded);
}
