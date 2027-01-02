#include <array>
#include <doctest/doctest.h>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/passes/volumetric/volume_transfer_function.hpp>
#include <string_view>
#include <vector>

TEST_CASE("volume transfer function lut is the 6-B3 preset contract") {
    using namespace nxt::renderer;

    CHECK(kVolumeTransferLutWidth == 256u);
    CHECK(kVolumeTransferPresetCount == 7u);
    CHECK(kVolumeTransferChannels == 4u);
    CHECK(kVolumeTransferTexelBytes == 16u);
    CHECK(kVolumeTransferLutBytes == static_cast<std::uint64_t>(kVolumeTransferLutWidth) * kVolumeTransferTexelBytes);
    CHECK(kVolumeTransferLutFloatCount == static_cast<std::size_t>(kVolumeTransferLutWidth) * kVolumeTransferChannels);
    CHECK(kVolumeTransferPresetAtlasFloatCount ==
          static_cast<std::size_t>(kVolumeTransferLutWidth) * kVolumeTransferPresetCount * kVolumeTransferChannels);

    // 프리셋 → LUT 인덱스가 모델 열거 순서와 같다. 기존 6-B3 순서도 유지한다.
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::Texel) == 0u);
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::BlueRed) == 1u);
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::Blackbody) == 2u);
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::Grayscale) == 3u);
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::Bone) == 4u);
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::SoftTissue) == 5u);
    CHECK(volumeTransferPresetIndex(VolumeTransferPreset::Air) == 6u);

    // 로그·CLI 이름이 고정되어 있다.
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::Texel)) == "texel");
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::BlueRed)) == "blue-red");
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::Blackbody)) == "blackbody");
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::Grayscale)) == "grayscale");
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::Bone)) == "bone");
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::SoftTissue)) == "soft-tissue");
    CHECK(std::string_view(volumeTransferPresetName(VolumeTransferPreset::Air)) == "air");

    // 발산 매핑 끝점: 낮은 밀도가 파랑, 높은 밀도가 빨강이다.
    const std::array<float, 4> blueRedFirst = transferTexel(VolumeTransferPreset::BlueRed, 0u);
    CHECK(blueRedFirst[0] == doctest::Approx(0.0f));
    CHECK(blueRedFirst[2] == doctest::Approx(1.0f));
    CHECK(blueRedFirst[3] == doctest::Approx(0.0f));
    const std::array<float, 4> blueRedLast =
        transferTexel(VolumeTransferPreset::BlueRed, kVolumeTransferLutWidth - 1u);
    CHECK(blueRedLast[0] == doctest::Approx(1.0f));
    CHECK(blueRedLast[2] == doctest::Approx(0.0f));
    CHECK(blueRedLast[3] == doctest::Approx(1.0f));

    // 흑체 복사 끝점: 밀도 0은 검정, 밀도 1은 흰색이다.
    const std::array<float, 4> blackbodyFirst = transferTexel(VolumeTransferPreset::Blackbody, 0u);
    CHECK(blackbodyFirst[0] == doctest::Approx(0.0f));
    CHECK(blackbodyFirst[1] == doctest::Approx(0.0f));
    CHECK(blackbodyFirst[2] == doctest::Approx(0.0f));
    const std::array<float, 4> blackbodyLast =
        transferTexel(VolumeTransferPreset::Blackbody, kVolumeTransferLutWidth - 1u);
    CHECK(blackbodyLast[0] == doctest::Approx(1.0f));
    CHECK(blackbodyLast[1] == doctest::Approx(1.0f));
    CHECK(blackbodyLast[2] == doctest::Approx(1.0f));

    // 텍셀 프리셋 알파는 항등 ramp다 — 불투명도 배율만으로 6-B2 외관이 유지된다.
    const std::uint32_t mid = kVolumeTransferLutWidth / 2u;
    const float expectedMidAlpha = static_cast<float>(mid) / static_cast<float>(kVolumeTransferLutWidth - 1u);
    const std::array<float, 4> texelMid = transferTexel(VolumeTransferPreset::Texel, mid);
    CHECK(texelMid[3] == doctest::Approx(expectedMidAlpha));

    // 모든 프리셋에서 알파는 밀도에 대해 단조 비감소다. 거꾸로 매핑되면 앞→뒤
    // 합성이 밀도가 낮은 앞 샘플부터 가린다.
    for (std::uint32_t presetIndex = 0; presetIndex < kVolumeTransferPresetCount; ++presetIndex) {
        const VolumeTransferPreset preset = static_cast<VolumeTransferPreset>(presetIndex);
        float previousAlpha = 0.0f;
        for (std::uint32_t index = 0; index < kVolumeTransferLutWidth; ++index) {
            const std::array<float, 4> texel = transferTexel(preset, index);
            CHECK(texel[3] >= previousAlpha);
            previousAlpha = texel[3];
        }
    }

    // CPU 프리뷰 아틀라스는 결정적이고 행 순서가 프리셋 열거 순서다.
    const std::vector<float> first = makeVolumeTransferLutData();
    const std::vector<float> second = makeVolumeTransferLutData();
    CHECK(first == second);
    REQUIRE(first.size() == kVolumeTransferPresetAtlasFloatCount);
    const std::size_t blackbodyLastBase =
        ((static_cast<std::size_t>(volumeTransferPresetIndex(VolumeTransferPreset::Blackbody)) *
          kVolumeTransferLutWidth) +
         (kVolumeTransferLutWidth - 1u)) *
        kVolumeTransferChannels;
    CHECK(first[blackbodyLastBase + 0u] == doctest::Approx(1.0f));
    CHECK(first[blackbodyLastBase + 3u] == doctest::Approx(1.0f));
}
