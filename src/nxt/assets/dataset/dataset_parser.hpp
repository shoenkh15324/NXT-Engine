#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/types/cpu_dataset.hpp>
#include <span>
#include <string>

namespace nxt::assets::dataset {

/**
 * @brief 데이터셋 파싱 한 번의 결과이다.
 *
 * 성공하면 error가 None이고 dataset에 메타데이터·샘플이 채워진다. 실패하면
 * error·detail만 채워지고 dataset은 비어 있다.
 */
struct DatasetParseResult {
    DatasetError error{};
    CpuDataset dataset{};
    std::string detail{};

    /// @brief 파일 읽기 시간(나노초)이다. loadDatasetFile만 채운다.
    std::uint64_t readNs{0};

    /// @brief 파싱 시간(나노초)이다.
    std::uint64_t parseNs{0};

    [[nodiscard]]
    bool ok() const noexcept {
        return error.ok();
    }
};

/**
 * @brief 메모리의 데이터셋 바이트를 파싱한다 (6-C1).
 *
 * 파일 I/O가 없다. 형식은 확장자에서 정해 넘긴 format을 쓰며, 헤더의
 * format 지시자가 다르면 UnsupportedFormat으로 실패한다. contentHash는 넘긴
 * bytes 전체(헤더 포함)의 FNV-1a 64이다.
 *
 * @param[in] format     파일 확장자에서 고른 형식.
 * @param[in] bytes      파일 전체 바이트.
 * @param[in] limits     입력 상한.
 * @param[in] sourcePath metadata.sourcePath에 기록할 원본 경로.
 */
[[nodiscard]]
DatasetParseResult parseDataset(DatasetFormat format, std::span<const std::byte> bytes,
                                const DatasetLimits& limits = kDatasetLimits, std::filesystem::path sourcePath = {});

/**
 * @brief 파일을 읽어 데이터셋을 파싱한다 (6-C1).
 *
 * 경로는 contentRoot 기준이 아니라 호출자가 준 파일시스템 경로를 그대로 쓴다
 * (절대 경로 또는 현재 작업 디렉터리 기준). 확장자로 형식을 먼저 검사하므로
 * 지원하지 않는 확장자는 파일을 읽기 전에 UnsupportedFormat으로 끝난다.
 */
[[nodiscard]]
DatasetParseResult loadDatasetFile(const std::filesystem::path& path, const DatasetLimits& limits = kDatasetLimits);

} // namespace nxt::assets::dataset
