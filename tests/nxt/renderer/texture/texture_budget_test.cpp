#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/assets/gltf/gltf_contract.hpp>
#include <nxt/renderer/texture/texture_upload.hpp>
#include <vector>

namespace {

using nxt::renderer::planTextureUpload;
using nxt::renderer::TextureUploadData;
using nxt::renderer::TextureUploadError;
using nxt::renderer::TextureUploadPlan;

constexpr std::uint64_t kMiB = 1024ull * 1024ull;

/// @brief 프레임당 staging 예산이다(kGltfBudgets.uploadBytesPerFrame).
constexpr std::uint64_t kUploadBytesPerFrame = nxt::assets::gltf::kGltfBudgets.uploadBytesPerFrame;

std::vector<std::byte> rgba8(std::uint32_t width, std::uint32_t height) {
    return std::vector<std::byte>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
}

TextureUploadPlan plan(std::uint32_t width, std::uint32_t height, std::uint64_t byteLimit = kUploadBytesPerFrame) {
    const std::vector<std::byte> pixels = rgba8(width, height);
    return planTextureUpload(TextureUploadData{.pixels = pixels, .width = width, .height = height}, byteLimit);
}

} // namespace

TEST_CASE("2-B4 작은 텍스처와 큰 텍스처의 밉 체인 메모리를 비교한다") {
    const TextureUploadPlan small = plan(4, 2);
    const TextureUploadPlan large = plan(1024, 1024);

    REQUIRE(small.ok());
    REQUIRE(large.ok());

    INFO("small 4x2: mips=" << small.mipLevels << " staging=" << small.stagingBytes << "B gpu=" << small.gpuBytes
                            << "B");
    INFO("large 1024x1024: mips=" << large.mipLevels << " staging=" << large.stagingBytes << "B gpu=" << large.gpuBytes
                                  << "B");

    CHECK(small.mipLevels == 3);
    CHECK(small.stagingBytes == 32);
    CHECK(small.gpuBytes == 44);

    CHECK(large.mipLevels == 11);
    CHECK(large.stagingBytes == 4 * kMiB);
    CHECK(large.gpuBytes == 5592404);

    // 밉 체인은 mip 0보다 크고, RGBA8 2의 거듭제곱 정사각형에서는 4/3배를 넘지 않는다.
    CHECK(large.gpuBytes > large.stagingBytes);
    CHECK(large.gpuBytes * 3 <= large.stagingBytes * 4);
}

TEST_CASE("프레임 staging 예산을 넘는 단일 텍스처는 분할하지 않고 거부한다") {
    const TextureUploadPlan atLimit = plan(2048, 2048, kUploadBytesPerFrame);
    REQUIRE(atLimit.ok());
    CHECK(atLimit.stagingBytes == kUploadBytesPerFrame);

    const TextureUploadPlan overLimit = plan(2048, 2048, kUploadBytesPerFrame - 1);
    CHECK(overLimit.error == TextureUploadError::ByteLimitExceeded);
    CHECK(overLimit.stagingBytes == 0);
}

TEST_CASE("2-B4 배치의 GPU 바이트는 텍스처별 밉 체인 합과 같다") {
    const TextureUploadPlan first = plan(512, 512);
    const TextureUploadPlan second = plan(512, 512);
    const TextureUploadPlan tiny = plan(4, 2);

    REQUIRE(first.ok());
    REQUIRE(second.ok());
    REQUIRE(tiny.ok());

    const std::uint64_t totalStaging = first.stagingBytes + second.stagingBytes + tiny.stagingBytes;
    const std::uint64_t totalGpu = first.gpuBytes + second.gpuBytes + tiny.gpuBytes;

    INFO("batch staging=" << totalStaging << "B gpu=" << totalGpu << "B");

    CHECK(first.stagingBytes == kMiB);
    CHECK(totalStaging == (2 * kMiB) + 32);
    CHECK(first.gpuBytes == 1398100);
    CHECK(totalGpu == (2 * 1398100) + 44);
}
