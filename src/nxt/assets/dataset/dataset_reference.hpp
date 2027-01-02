#pragma once

#include <array>
#include <cstdint>
#include <nxt/assets/dataset/data_parameter.hpp>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nxt::assets::dataset {

// ---------------------------------------------------------------------------
// 프로젝트 저장용 데이터셋·프리셋 참조 스키마 (6-C5)
// ---------------------------------------------------------------------------

/// @brief 프로젝트 파일에 저장하는 데이터셋 메타데이터 요약이다.
struct DatasetMetadataSummary {
    DatasetFormat format{DatasetFormat::Raw3};
    std::array<std::uint32_t, 3> dims{1u, 1u, 1u};
    DatasetScalarType scalarType{DatasetScalarType::Float32};
    std::uint32_t channels{1u};
    float valueMin{0.0f};
    float valueMax{0.0f};
    std::array<float, 3> voxelSpacing{1.0f, 1.0f, 1.0f};
    std::string unit{};
    DatasetAxisOrder axisOrder{DatasetAxisOrder::Xyz};
    DatasetCoordinateSystem coordinateSystem{DatasetCoordinateSystem::RightHandedYUp};
    std::string recommendedTransfer{std::string{kDatasetDefaultTransfer}};
    std::uint32_t formatVersion{kDatasetFormatVersion};
    std::uint64_t fileBytes{0};
    std::uint64_t contentHash{0};

    [[nodiscard]]
    friend bool operator==(const DatasetMetadataSummary&, const DatasetMetadataSummary&) = default;
};

/// @brief 프로젝트에 저장하는 데이터셋 참조이다(경로·해시·메타데이터 요약).
struct DatasetReference {
    std::uint32_t schemaVersion{1};
    std::string path{};
    std::uint64_t contentHash{0};
    DatasetMetadataSummary summary{};

    [[nodiscard]]
    friend bool operator==(const DatasetReference&, const DatasetReference&) = default;
};

/// @brief 메타데이터를 프로젝트 저장용 요약으로 바꾼다.
[[nodiscard]]
DatasetMetadataSummary summarizeDatasetMetadata(const DatasetMetadata& metadata);

/// @brief 메타데이터로 프로젝트 데이터셋 참조를 만든다.
[[nodiscard]]
DatasetReference makeDatasetReference(const DatasetMetadata& metadata);

/// @brief 참조가 현재 메타데이터와 같은 파일·내용인지 확인한다.
[[nodiscard]]
bool datasetReferenceMatches(const DatasetReference& reference, const DatasetMetadata& metadata) noexcept;

/// @brief 프리셋의 출처 분류이다.
enum class PresetSource : std::uint8_t {
    Builtin = 0,
    User,
    Project,
    Count,
};

[[nodiscard]]
constexpr std::string_view toString(PresetSource source) noexcept {
    switch (source) {
        case PresetSource::Builtin:
            return "builtin";
        case PresetSource::User:
            return "user";
        case PresetSource::Project:
            return "project";
        case PresetSource::Count:
            break;
    }
    return "unknown";
}

[[nodiscard]]
std::optional<PresetSource> presetSourceFromName(std::string_view name) noexcept;

/**
 * @brief 프로젝트·프리셋 문서가 참조하는 프리셋 식별자이다.
 *
 * 프리셋 내용 자체는 7-A9 Preset 저장소가 소유하고, 프로젝트는 key·source·해시로
 * 같은 프리셋을 재현한다. parametersHash는 DataParameterState 직렬화의 FNV-1a 64이다.
 */
struct PresetReference {
    std::uint32_t schemaVersion{1};
    std::string key{};
    PresetSource source{PresetSource::Builtin};
    std::uint64_t parametersHash{0};

    [[nodiscard]]
    friend bool operator==(const PresetReference&, const PresetReference&) = default;
};

/// @brief 파라미터 상태로 프리셋 참조를 만든다.
[[nodiscard]]
PresetReference makePresetReference(std::string key, PresetSource source, const DataParameterState& parameters);

/// @brief 참조 스키마 오류 코드이다.
enum class DatasetReferenceErrorCode : std::uint8_t {
    None = 0,
    ParseError,
    VersionMismatch,
    MissingField,
    InvalidField,
    Count,
};

struct DatasetReferenceError {
    DatasetReferenceErrorCode code{DatasetReferenceErrorCode::None};
    std::string key{};

    [[nodiscard]]
    friend bool operator==(const DatasetReferenceError&, const DatasetReferenceError&) = default;

    [[nodiscard]]
    bool ok() const noexcept {
        return code == DatasetReferenceErrorCode::None;
    }

    [[nodiscard]]
    std::string_view messageKey() const noexcept;
};

[[nodiscard]]
constexpr std::string_view toString(DatasetReferenceErrorCode code) noexcept {
    switch (code) {
        case DatasetReferenceErrorCode::None:
            return "none";
        case DatasetReferenceErrorCode::ParseError:
            return "parse_error";
        case DatasetReferenceErrorCode::VersionMismatch:
            return "version_mismatch";
        case DatasetReferenceErrorCode::MissingField:
            return "missing_field";
        case DatasetReferenceErrorCode::InvalidField:
            return "invalid_field";
        case DatasetReferenceErrorCode::Count:
            break;
    }
    return "unknown";
}

/// @brief `nxt-dataset-ref 1` 텍스트 직렬화·파싱이다.
[[nodiscard]]
std::string serializeDatasetReference(const DatasetReference& reference);

struct DatasetReferenceParseResult {
    DatasetReferenceError error{};
    DatasetReference reference{};

    [[nodiscard]]
    bool ok() const noexcept {
        return error.ok();
    }
};

[[nodiscard]]
DatasetReferenceParseResult parseDatasetReference(std::string_view text);

/// @brief `nxt-preset-ref 1` 텍스트 직렬화·파싱이다.
[[nodiscard]]
std::string serializePresetReference(const PresetReference& reference);

struct PresetReferenceParseResult {
    DatasetReferenceError error{};
    PresetReference reference{};

    [[nodiscard]]
    bool ok() const noexcept {
        return error.ok();
    }
};

[[nodiscard]]
PresetReferenceParseResult parsePresetReference(std::string_view text);

/// @brief FNV-1a 64 해시이다. 직렬화 키·참조의 결정적 동일성 판정에 쓴다.
[[nodiscard]]
std::uint64_t hashText(std::string_view text) noexcept;

} // namespace nxt::assets::dataset
