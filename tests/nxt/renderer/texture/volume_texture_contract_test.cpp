#include <doctest/doctest.h>
#include <nxt/graphics/rhi/resource/sampler.hpp>
#include <nxt/renderer/texture/volume_texture.hpp>

TEST_CASE("volume texture constants follow the 6-B1 contract") {
    using namespace nxt::renderer;

    CHECK(kVolumeTextureWidth == 32u);
    CHECK(kVolumeTextureHeight == 32u);
    CHECK(kVolumeTextureDepth == 32u);
    CHECK(kVolumeTextureChannels == 4u);
    CHECK(kVolumeTextureVoxelCount == 32768u);
    CHECK(kVolumeTextureTexelBytes == 16u);
    CHECK(kVolumeTextureBytes == 524288u);
    CHECK(kVolumeTextureFloatCount == 131072u);

    CHECK(kVolumeSampleSet == 0u);
    CHECK(kVolumeSampleSamplerBinding == 0u);
    CHECK(kVolumeSampleOutputBinding == 1u);
    CHECK(kVolumeSampleSamplerBinding != kVolumeSampleOutputBinding);
    CHECK(kVolumeSampleProbeCount == 4u);
    CHECK(kVolumeSampleWorkgroupSize == 4u);
    CHECK(kVolumeSampleWorkgroupSize >= kVolumeSampleProbeCount);
    CHECK(kVolumeSampleOutputFloats == 16u);
    CHECK(kVolumeSampleOutputBytes == 64u);
    CHECK(kVolumeSampleTolerance == doctest::Approx(1.0e-4f));

    CHECK(VolumeTexture::format() == nxt::graphics::rhi::Format::R32G32B32A32Sfloat);
    CHECK(VolumeTexture::memoryBytesFor() == 524288u);
}

TEST_CASE("volume sampler wraps all three axes independently (6-B1)") {
    using namespace nxt::renderer;
    using namespace nxt::graphics::rhi;

    const SamplerDesc defaults{};
    CHECK(defaults.magFilter == Filter::Linear);
    CHECK(defaults.minFilter == Filter::Linear);
    CHECK(defaults.mipmapMode == MipmapMode::Linear);
    CHECK(defaults.addressU == AddressMode::Repeat);
    CHECK(defaults.addressV == AddressMode::Repeat);
    CHECK(defaults.addressW == AddressMode::Repeat);
    CHECK(defaults.compareEnabled == false);

    const SamplerDesc volume = volumeSamplerDesc();
    CHECK(volume.magFilter == Filter::Linear);
    CHECK(volume.minFilter == Filter::Linear);
    CHECK(volume.mipmapMode == MipmapMode::Nearest);
    CHECK(volume.addressU == AddressMode::ClampToEdge);
    CHECK(volume.addressV == AddressMode::ClampToEdge);
    CHECK(volume.addressW == AddressMode::ClampToEdge);
    CHECK(volume.compareEnabled == false);
}

TEST_CASE("volume probes point at shared texels and one clamped out-of-range texel (6-B1)") {
    using namespace nxt::renderer;

    const VolumeProbeTexel origin = volumeProbeTexel(0u);
    CHECK(origin.x == 0u);
    CHECK(origin.y == 0u);
    CHECK(origin.z == 0u);

    const VolumeProbeTexel farCorner = volumeProbeTexel(1u);
    CHECK(farCorner.x == kVolumeTextureWidth - 1u);
    CHECK(farCorner.y == kVolumeTextureHeight - 1u);
    CHECK(farCorner.z == kVolumeTextureDepth - 1u);

    const VolumeProbeTexel center = volumeProbeTexel(2u);
    CHECK(center.x == kVolumeTextureWidth / 2u);
    CHECK(center.y == kVolumeTextureHeight / 2u);
    CHECK(center.z == kVolumeTextureDepth / 2u);

    // 프로브 3은 (u=-0.5, v=1.5, w=깊이 중앙)이므로 ClampToEdge가 이 텍셀에 고정한다.
    const VolumeProbeTexel clamped = volumeProbeTexel(3u);
    CHECK(clamped.x == 0u);
    CHECK(clamped.y == kVolumeTextureHeight - 1u);
    CHECK(clamped.z == kVolumeTextureDepth / 2u);
}

TEST_CASE("volume texel packing places density first and color after (6-B1)") {
    using namespace nxt::renderer;

    const VolumeTexel texel{.density = 0.25f, .color = std::array<float, 3>{0.5f, 0.75f, 1.0f}};
    const std::array<float, 4> packed = packVolumeTexel(texel);
    CHECK(packed[0] == doctest::Approx(0.25f));
    CHECK(packed[1] == doctest::Approx(0.5f));
    CHECK(packed[2] == doctest::Approx(0.75f));
    CHECK(packed[3] == doctest::Approx(1.0f));
}

TEST_CASE("volume initial data is deterministic and x-fastest (6-B1)") {
    using namespace nxt::renderer;

    const VolumeTexel corner = initialVolumeTexel(0u, 0u, 0u);
    CHECK(corner.density == doctest::Approx(0.0f));
    CHECK(corner.color[0] == doctest::Approx(0.015625f));
    CHECK(corner.color[1] == doctest::Approx(0.015625f));
    CHECK(corner.color[2] == doctest::Approx(0.015625f));

    const VolumeTexel opposite =
        initialVolumeTexel(kVolumeTextureWidth - 1u, kVolumeTextureHeight - 1u, kVolumeTextureDepth - 1u);
    CHECK(opposite.density == doctest::Approx(0.0f));
    CHECK(opposite.color[0] == doctest::Approx(0.984375f));

    const VolumeTexel center =
        initialVolumeTexel(kVolumeTextureWidth / 2u, kVolumeTextureHeight / 2u, kVolumeTextureDepth / 2u);
    CHECK(center.density > 0.5f);
    CHECK(center.density < 1.0f);
    CHECK(center.color[0] == doctest::Approx(0.515625f));
    CHECK(center.color[2] == doctest::Approx(0.515625f));

    // 프로브 3 기대 텍셀은 프로브 0과 다른 색을 가져야 래핑 오류를 가려낼 수 있다.
    const VolumeTexel clamped =
        initialVolumeTexel(volumeProbeTexel(3u).x, volumeProbeTexel(3u).y, volumeProbeTexel(3u).z);
    CHECK(clamped.density == doctest::Approx(0.0f));
    CHECK(clamped.color[0] == doctest::Approx(0.015625f));
    CHECK(clamped.color[1] == doctest::Approx(0.984375f));
    CHECK(clamped.color[2] == doctest::Approx(0.515625f));

    const std::vector<float> first = makeInitialVolumeData();
    const std::vector<float> second = makeInitialVolumeData();
    CHECK(first.size() == kVolumeTextureFloatCount);
    CHECK(first == second);

    // x가 가장 빠르고 y, z 순서로 빈틈없이 배치된다. Extent3D 복사 순서와 같다.
    const std::size_t rowFloats = static_cast<std::size_t>(kVolumeTextureWidth) * kVolumeTextureChannels;
    const std::size_t sliceFloats = rowFloats * static_cast<std::size_t>(kVolumeTextureHeight);
    CHECK(first[4u + 1u] == doctest::Approx(0.046875f));
    CHECK(first[rowFloats + 2u] == doctest::Approx(0.046875f));
    CHECK(first[sliceFloats + 3u] == doctest::Approx(0.046875f));

    bool allInRange = true;
    for (const float value : first) {
        allInRange = allInRange && (value >= 0.0f) && (value <= 1.0f);
    }
    CHECK(allInRange);
}

TEST_CASE("volume resolution sweep contract follows size formulas (6-B4)") {
    using namespace nxt::renderer;

    CHECK(kDefaultVolumeTextureSize == 32u);
    CHECK(kMinVolumeTextureSize == 8u);
    CHECK(kMaxVolumeTextureSize == 128u);

    // 해상도 공식이 6-B1 기본 상수와 일치한다.
    CHECK(volumeTextureVoxelCount(32u) == kVolumeTextureVoxelCount);
    CHECK(volumeTextureBytesFor(32u) == kVolumeTextureBytes);
    CHECK(volumeTextureFloatCountFor(32u) == kVolumeTextureFloatCount);
    CHECK(volumeTextureBytesFor(16u) == 65536u);
    CHECK(volumeTextureBytesFor(64u) == 4194304u);
    CHECK(volumeTextureBytesFor(128u) == 33554432u);
    CHECK(VolumeTexture::memoryBytesFor(16u) == 65536u);
    CHECK(VolumeTexture::memoryBytesFor(64u) == 4194304u);

    // 클램프는 하한·상한 밖만 자른다.
    CHECK(clampVolumeTextureSize(1u) == kMinVolumeTextureSize);
    CHECK(clampVolumeTextureSize(8u) == 8u);
    CHECK(clampVolumeTextureSize(64u) == 64u);
    CHECK(clampVolumeTextureSize(1000u) == kMaxVolumeTextureSize);

    // 프로브 좌표가 volume_sample.comp의 probeCoordinate(size)와 같은 공식이다.
    const VolumeProbeTexel corner16 = volumeProbeTexel(1u, 16u);
    CHECK(corner16.x == 15u);
    CHECK(corner16.y == 15u);
    CHECK(corner16.z == 15u);
    const VolumeProbeTexel center64 = volumeProbeTexel(2u, 64u);
    CHECK(center64.x == 32u);
    CHECK(center64.y == 32u);
    CHECK(center64.z == 32u);
    const VolumeProbeTexel clamped16 = volumeProbeTexel(3u, 16u);
    CHECK(clamped16.x == 0u);
    CHECK(clamped16.y == 15u);
    CHECK(clamped16.z == 8u);

    // 해상도별 초기 데이터는 결정적이고 크기 공식과 같다.
    const std::vector<float> data16 = makeInitialVolumeData(16u);
    CHECK(data16.size() == volumeTextureFloatCountFor(16u));
    CHECK(data16 == makeInitialVolumeData(16u));

    const VolumeTexel corner16Texel = initialVolumeTexel(0u, 0u, 0u, 16u);
    CHECK(corner16Texel.density == doctest::Approx(0.0f));
    CHECK(corner16Texel.color[0] == doctest::Approx(0.03125f));
    const VolumeTexel center16Texel = initialVolumeTexel(8u, 8u, 8u, 16u);
    CHECK(center16Texel.density > 0.5f);
    CHECK(center16Texel.density < 1.0f);
}

TEST_CASE("volume upload result defaults to not started (6-C2)") {
    using namespace nxt::renderer;

    const VolumeUploadResult result{};
    CHECK_FALSE(result.ok);
    CHECK_FALSE(result.completed);
    CHECK(result.consumedBytes == 0u);
    CHECK(result.commitNs == 0u);
}
