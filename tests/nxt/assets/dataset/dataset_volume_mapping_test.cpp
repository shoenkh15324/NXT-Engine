#include <doctest/doctest.h>
#include <nxt/assets/dataset/dataset_volume_mapping.hpp>
#include <vector>

namespace {

using nxt::assets::CpuDataset;
using nxt::assets::dataset::DatasetMetadata;
using nxt::assets::dataset::kDatasetConstantNormalizedValue;
using nxt::assets::dataset::kDatasetVolumeChannels;
using nxt::assets::dataset::makeDatasetVolumeData;
using nxt::assets::dataset::mapDatasetVolumeRange;
using nxt::assets::dataset::normalizeDatasetScalar;

CpuDataset makeDataset(std::array<std::uint32_t, 3> dims, float minValue, float maxValue,
                       std::vector<float> samples) {
    CpuDataset dataset;
    dataset.metadata.dims = dims;
    dataset.metadata.valueMin = minValue;
    dataset.metadata.valueMax = maxValue;
    dataset.metadata.fileBytes = samples.size() * sizeof(float);
    dataset.samples = std::move(samples);
    return dataset;
}

} // namespace

TEST_CASE("스칼라 정규화는 범위를 [0,1]로 매핑하고 상수 데이터를 처리한다 (6-C2)") {
    DatasetMetadata metadata;
    metadata.valueMin = -2.0f;
    metadata.valueMax = 6.0f;

    CHECK(normalizeDatasetScalar(-2.0f, metadata) == doctest::Approx(0.0f));
    CHECK(normalizeDatasetScalar(2.0f, metadata) == doctest::Approx(0.5f));
    CHECK(normalizeDatasetScalar(6.0f, metadata) == doctest::Approx(1.0f));
    CHECK(normalizeDatasetScalar(-100.0f, metadata) == doctest::Approx(0.0f));
    CHECK(normalizeDatasetScalar(100.0f, metadata) == doctest::Approx(1.0f));

    DatasetMetadata constant;
    constant.valueMin = 3.0f;
    constant.valueMax = 3.0f;
    CHECK(constant.valueSpan() == doctest::Approx(0.0f));
    CHECK(normalizeDatasetScalar(3.0f, constant) == doctest::Approx(kDatasetConstantNormalizedValue));
    CHECK(normalizeDatasetScalar(-5.0f, constant) == doctest::Approx(kDatasetConstantNormalizedValue));
    CHECK(kDatasetConstantNormalizedValue == doctest::Approx(0.5f));
}

TEST_CASE("데이터셋 매핑은 비정육면체를 정육면체로 리샘플하고 RGBA를 채운다 (6-C2)") {
    // dims=4,3,2, 샘플 0..23. 대상 8^3.
    std::vector<float> samples(24u);
    for (std::size_t index = 0; index < samples.size(); ++index) {
        samples[index] = static_cast<float>(index);
    }
    const CpuDataset dataset = makeDataset({4u, 3u, 2u}, 0.0f, 23.0f, samples);

    const std::vector<float> volume = makeDatasetVolumeData(dataset, 8u);
    const std::size_t targetVoxels = 8u * 8u * 8u;
    REQUIRE(volume.size() == targetVoxels * kDatasetVolumeChannels);

    // 첫 대상 복셀 (0,0,0) -> 원본 (0,0,0).
    CHECK(volume[0] == doctest::Approx(0.0f));
    CHECK(volume[1] == doctest::Approx(0.0f));
    CHECK(volume[2] == doctest::Approx(0.0f));
    CHECK(volume[3] == doctest::Approx(0.0f));

    // 마지막 대상 복셀 (7,7,7) -> 원본 (3,2,1) = index 23.
    const std::size_t lastBase = (targetVoxels - 1u) * kDatasetVolumeChannels;
    CHECK(volume[lastBase + 0u] == doctest::Approx(1.0f));
    CHECK(volume[lastBase + 1u] == doctest::Approx(1.0f));
    CHECK(volume[lastBase + 2u] == doctest::Approx(1.0f));
    CHECK(volume[lastBase + 3u] == doctest::Approx(1.0f));

    // 대상 (4,4,4) -> 원본 (2,1,1) = index 2 + 4*(1 + 3*1) = 18 -> 18/23.
    const std::size_t centerIndex = (4u + 8u * (4u + 8u * 4u));
    const std::size_t centerBase = centerIndex * kDatasetVolumeChannels;
    const float expectedCenter = 18.0f / 23.0f;
    CHECK(volume[centerBase + 0u] == doctest::Approx(expectedCenter));
    CHECK(volume[centerBase + 1u] == doctest::Approx(expectedCenter));
    CHECK(volume[centerBase + 2u] == doctest::Approx(expectedCenter));
    CHECK(volume[centerBase + 3u] == doctest::Approx(expectedCenter));
}

TEST_CASE("데이터셋 매핑은 x-fastest 대상 순서와 구간 매핑이 일관된다 (6-C2)") {
    // dims=2,1,3, 대상 4^3. 구간 매핑이 전체 매핑과 같아야 한다.
    std::vector<float> samples(6u);
    for (std::size_t index = 0; index < samples.size(); ++index) {
        samples[index] = static_cast<float>(index);
    }
    const CpuDataset dataset = makeDataset({2u, 1u, 3u}, 0.0f, 5.0f, samples);

    const std::vector<float> full = makeDatasetVolumeData(dataset, 4u);
    REQUIRE(full.size() == 64u * kDatasetVolumeChannels);

    // 대상 (1,2,3): sx=(1*2)/4=0, sy=(2*1)/4=0, sz=(3*3)/4=2 -> src=4 -> 4/5.
    const std::size_t targetIndex = 1u + (4u * (2u + (4u * 3u)));
    CHECK(full[targetIndex * kDatasetVolumeChannels] == doctest::Approx(4.0f / 5.0f));

    std::vector<float> slice(20u * kDatasetVolumeChannels, 0.0f);
    const std::size_t written = mapDatasetVolumeRange(dataset, 4u, 10u, 20u, slice);
    REQUIRE(written == 20u);
    for (std::size_t i = 0; i < 20u * kDatasetVolumeChannels; ++i) {
        CHECK(slice[i] == doctest::Approx(full[(10u * kDatasetVolumeChannels) + i]));
    }

    const std::vector<float> again = makeDatasetVolumeData(dataset, 4u);
    CHECK(again == full);
}

TEST_CASE("데이터셋 매핑은 잘못된 입력과 범위 밖 요청을 거부한다 (6-C2)") {
    std::vector<float> samples(4u, 1.0f);
    const CpuDataset dataset = makeDataset({2u, 2u, 1u}, 0.0f, 1.0f, samples);

    CHECK(makeDatasetVolumeData(dataset, 0u).empty());

    std::vector<float> out(4u * kDatasetVolumeChannels, 0.0f);
    CHECK(mapDatasetVolumeRange(dataset, 2u, 8u, 1u, out) == 0u);
    std::vector<float> tooSmall(3u, 0.0f);
    CHECK(mapDatasetVolumeRange(dataset, 2u, 0u, 1u, tooSmall) == 0u);

    CpuDataset truncated = makeDataset({2u, 2u, 1u}, 0.0f, 1.0f, std::vector<float>(3u, 0.0f));
    CHECK(makeDatasetVolumeData(truncated, 2u).empty());
}
