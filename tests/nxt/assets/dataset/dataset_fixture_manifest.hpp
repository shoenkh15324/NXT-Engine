#pragma once

#include <cstdint>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <string_view>

namespace nxt::test::dataset {

using Error = nxt::assets::dataset::DatasetErrorCode;

/**
 * @brief 6-C1 데이터셋 fixture 하나의 계약이다.
 *
 * `path`는 `tests/` 기준 상대 경로다. `fnv1a64`는 파일 바이트 전체의
 * FNV-1a 64 해시이며, `docs/assets/dataset-contract.md`의 표와 같아야 한다.
 */
struct FixtureFile {
    std::string_view name;
    std::string_view path;
    bool present;
    std::uint64_t fnv1a64;
    Error expectedError;
    std::string_view usage;
};

/// @brief 6-C1 fixture 목록이다. 문서 표와 해시가 일치해야 한다.
inline constexpr FixtureFile kFixtures[] = {
    {"scalar_4x3x2_csv", "fixtures/dataset/scalar_4x3x2.csv", true, 0xc2481a7a447c86b4ULL, Error::None,
     "CSV 정상, float32, x-fastest, spacing·unit·transfer"},
    {"scalar_3x2x2_uint16_raw", "fixtures/dataset/scalar_3x2x2_uint16.raw", true, 0x0c7a9c373860b6f7ULL,
     Error::None, "raw3 정상, uint16 리틀엔디언"},
    {"scalar_2x2x2_float32_raw", "fixtures/dataset/scalar_2x2x2_float32.raw", true, 0xc0cca2570eea16f6ULL,
     Error::None, "raw3 정상, float32, 음수·범위"},
    {"scalar_2x2x2_int16_raw", "fixtures/dataset/scalar_2x2x2_int16.raw", true, 0x3c7bdb0b8c4fd2e1ULL,
     Error::None, "raw3 정상, int16, unit"},
    {"scalar_2x2x2_uint8_raw", "fixtures/dataset/scalar_2x2x2_uint8.raw", true, 0xeaff38a333420ca1ULL,
     Error::None, "raw3 정상, uint8"},
    {"corrupt_header_raw", "fixtures/dataset/corrupt_header.raw", true, 0xf88a36bf100fbdc5ULL,
     Error::MalformedHeader, "매직 줄 오류"},
    {"unsupported_format_obj", "fixtures/dataset/unsupported_format.obj", true, 0x9b4a0d0e43a4f4e1ULL,
     Error::UnsupportedFormat, "지원하지 않는 확장자"},
    {"unsupported_version_raw", "fixtures/dataset/unsupported_version.raw", true, 0x1362bcadaf8edb86ULL,
     Error::UnsupportedFormat, "지원하지 않는 헤더 버전"},
    {"unsupported_scalar_raw", "fixtures/dataset/unsupported_scalar.raw", true, 0xa4abd9ad622a75e2ULL,
     Error::UnsupportedScalarType, "float64 스칼라"},
    {"missing_field_raw", "fixtures/dataset/missing_field.raw", true, 0x84d48366631fc6f0ULL,
     Error::MissingRequiredField, "scalar 지시자 누락"},
    {"invalid_dimensions_raw", "fixtures/dataset/invalid_dimensions.raw", true, 0x5a210127f3e8322bULL,
     Error::InvalidDimensions, "0 차원"},
    {"dimension_mismatch_raw", "fixtures/dataset/dimension_mismatch.raw", true, 0x8c89523717926f69ULL,
     Error::DimensionMismatch, "raw 페이로드 길이 불일치"},
    {"malformed_value_csv", "fixtures/dataset/malformed_value.csv", true, 0xdffeced65fa92cd6ULL,
     Error::MalformedValue, "CSV 값 구문 오류"},
    {"csv_row_mismatch_csv", "fixtures/dataset/csv_row_mismatch.csv", true, 0x1c375f188c2e3cfbULL,
     Error::DimensionMismatch, "CSV 행 수 불일치"},
    {"non_finite_raw", "fixtures/dataset/non_finite.raw", true, 0x6fd9619349ae7b96ULL,
     Error::NonFiniteValue, "float32 NaN 샘플"},
    {"invalid_spacing_raw", "fixtures/dataset/invalid_spacing.raw", true, 0x39e3dfbe63745cfbULL,
     Error::InvalidSpacing, "0 복셀 간격"},
    {"invalid_metadata_raw", "fixtures/dataset/invalid_metadata.raw", true, 0x4bef82afd6ce06faULL,
     Error::InvalidMetadata, "지원하지 않는 axes"},
    {"missing_dataset_raw", "fixtures/dataset/missing_dataset.raw", false, 0x0000000000000000ULL,
     Error::FileNotFound, "존재하지 않는 파일"},
};

} // namespace nxt::test::dataset
