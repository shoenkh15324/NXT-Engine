#pragma once

#include <cstddef>
#include <cstdint>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/types/cpu_dataset.hpp>
#include <span>
#include <vector>

namespace nxt::assets::dataset {

/// @brief GPU 볼륨 텍스처의 복셀당 채널 수이다 (R=밀도, GBA=색).
inline constexpr std::uint32_t kDatasetVolumeChannels = 4u;

/// @brief 스칼라 값 범위가 상수일 때(span == 0) 쓰는 정규화 값이다.
inline constexpr float kDatasetConstantNormalizedValue = 0.5f;

/// @brief 정육면체 볼륨 한 변이 size일 때 복셀 수이다.
[[nodiscard]]
constexpr std::uint64_t datasetVolumeVoxelCount(std::uint32_t size) noexcept {
    return static_cast<std::uint64_t>(size) * size * size;
}

/// @brief 스칼라 값을 메타데이터 범위 기준 [0,1]로 정규화한다.
///
/// valueMin/valueMax 사이를 선형으로 매핑하고 범위 밖은 클램프한다. 범위가
/// 0인 상수 데이터는 kDatasetConstantNormalizedValue(0.5)를 돌려준다.
[[nodiscard]]
float normalizeDatasetScalar(float value, const DatasetMetadata& metadata) noexcept;

/**
 * @brief 데이터셋의 대상 복셀 구간을 RGBA32F 값으로 바꾼다 (6-C2).
 *
 * 대상 해상도는 정육면체 `targetSize`이고 배치는 x가 가장 빠르다. 데이터셋
 * 차원이 정육면체가 아니어도 복셀 중심을 최근접 매핑해 정육면체로 리샘플한다:
 * `s = (target * sourceDim) / targetSize`. R=정규화 밀도, GBA=같은 밀도의
 * 회색 색이므로 스칼라 데이터도 모든 TF 프리셋에서 외관이 바뀐다.
 *
 * @param[in]  dataset     CPU 데이터셋. metadata와 samples가 유효해야 한다.
 * @param[in]  targetSize  대상 정육면체 한 변 복셀 수.
 * @param[in]  firstVoxel  시작 대상 복셀 선형 인덱스.
 * @param[in]  voxelCount  변환할 대상 복셀 수.
 * @param[out] outRgba     출력 float 배열. voxelCount * 4개 이상이어야 한다.
 * @return 실제로 쓴 복셀 수. 입력이 잘못되면 0이다.
 */
[[nodiscard]]
std::size_t mapDatasetVolumeRange(const CpuDataset& dataset, std::uint32_t targetSize, std::uint64_t firstVoxel,
                                  std::uint64_t voxelCount, std::span<float> outRgba) noexcept;

/**
 * @brief 데이터셋 전체를 대상 정육면체 볼륨의 RGBA32F float 배열로 만든다.
 *
 * 테스트·작은 데이터 경로용 편의 함수이다. AssetLoader는 프레임 예산 안에서
 * mapDatasetVolumeRange()를 구간별로 호출한다. 입력이 잘못되면 빈 벡터이다.
 */
[[nodiscard]]
std::vector<float> makeDatasetVolumeData(const CpuDataset& dataset, std::uint32_t targetSize);

} // namespace nxt::assets::dataset
