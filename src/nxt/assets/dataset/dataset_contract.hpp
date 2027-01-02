#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace nxt::assets::dataset {

// ---------------------------------------------------------------------------
// 지원 표
// ---------------------------------------------------------------------------

/// @brief 지원하는 데이터셋 컨테이너 형식이다. 확장자와 헤더 format 지시자가 함께 정한다.
enum class DatasetFormat : std::uint8_t {
    Raw3 = 0, ///< 텍스트 헤더 뒤에 고정 폭 스칼라 배열이 오는 바이너리(.raw)
    Csv,      ///< 텍스트 헤더 뒤에 쉼표로 구분한 스칼라 행이 오는 CSV(.csv)
    Count,
};

/// @brief 원본 스칼라 값의 저장 형식이다. 파싱 결과 샘플은 항상 float32로 보관한다.
enum class DatasetScalarType : std::uint8_t {
    UInt8 = 0,
    UInt16,
    Int16,
    Float32,
    Count,
};

/// @brief 값 나열 순서(축 순서)이다. XYZ는 X가 가장 빠르고 그다음 Y, 마지막이 Z이다.
enum class DatasetAxisOrder : std::uint8_t {
    Xyz = 0,
    Count,
};

/// @brief 볼륨 좌표계 규약이다. 렌더러 카메라·투영과 같은 오른손·Y 위 규약을 쓴다.
enum class DatasetCoordinateSystem : std::uint8_t {
    RightHandedYUp = 0,
    Count,
};

/// @brief enum 값을 배열 인덱스로 바꾼다.
template <typename Enum>
[[nodiscard]]
constexpr std::size_t toIndex(Enum value) noexcept {
    return static_cast<std::size_t>(value);
}

/// @brief 지원하는 형식·스칼라 타입·축 순서·좌표계이다.
struct DatasetSupport {
    std::array<bool, toIndex(DatasetFormat::Count)> formats{};
    std::array<bool, toIndex(DatasetScalarType::Count)> scalarTypes{};
    std::array<bool, toIndex(DatasetAxisOrder::Count)> axisOrders{};
    std::array<bool, toIndex(DatasetCoordinateSystem::Count)> coordinateSystems{};
};

/// @brief 실제로 지원하는 조합이다. 불변이므로 스레드 간 공유해도 된다.
inline constexpr DatasetSupport kDatasetSupport = [] {
    DatasetSupport support{};

    support.formats[toIndex(DatasetFormat::Raw3)] = true;
    support.formats[toIndex(DatasetFormat::Csv)] = true;

    support.scalarTypes[toIndex(DatasetScalarType::UInt8)] = true;
    support.scalarTypes[toIndex(DatasetScalarType::UInt16)] = true;
    support.scalarTypes[toIndex(DatasetScalarType::Int16)] = true;
    support.scalarTypes[toIndex(DatasetScalarType::Float32)] = true;

    support.axisOrders[toIndex(DatasetAxisOrder::Xyz)] = true;
    support.coordinateSystems[toIndex(DatasetCoordinateSystem::RightHandedYUp)] = true;

    return support;
}();

[[nodiscard]]
constexpr bool isSupported(DatasetFormat value) noexcept {
    return kDatasetSupport.formats[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(DatasetScalarType value) noexcept {
    return kDatasetSupport.scalarTypes[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(DatasetAxisOrder value) noexcept {
    return kDatasetSupport.axisOrders[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(DatasetCoordinateSystem value) noexcept {
    return kDatasetSupport.coordinateSystems[toIndex(value)];
}

/// @brief 스칼라 타입 하나가 원본 파일에서 차지하는 바이트 수이다.
[[nodiscard]]
constexpr std::uint32_t scalarByteSize(DatasetScalarType type) noexcept {
    switch (type) {
        case DatasetScalarType::UInt8:
            return 1u;
        case DatasetScalarType::UInt16:
        case DatasetScalarType::Int16:
            return 2u;
        case DatasetScalarType::Float32:
            return 4u;
        case DatasetScalarType::Count:
            break;
    }
    return 0u;
}

namespace detail {

constexpr char lowerAsciiChar(char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

constexpr bool equalsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t index = 0; index < lhs.size(); ++index) {
        if (lowerAsciiChar(lhs[index]) != lowerAsciiChar(rhs[index])) {
            return false;
        }
    }
    return true;
}

} // namespace detail

/**
 * @brief 파일 확장자 문자열로 형식을 고른다. 지원하지 않는 확장자면 nullopt이다.
 *
 * 대소문자를 구분하지 않으며 `.raw` → Raw3, `.csv` → Csv만 받는다.
 */
[[nodiscard]]
constexpr std::optional<DatasetFormat> formatFromExtension(std::string_view extension) noexcept {
    if (detail::equalsIgnoreCase(extension, ".raw")) {
        return DatasetFormat::Raw3;
    }
    if (detail::equalsIgnoreCase(extension, ".csv")) {
        return DatasetFormat::Csv;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// 형식 상수
// ---------------------------------------------------------------------------

/// @brief 파일 첫 줄의 매직 토큰이다.
inline constexpr std::string_view kDatasetMagic = "nxt-dataset";

/// @brief 이 구현이 읽는 헤더 버전이다. 다른 버전은 UnsupportedFormat으로 거부한다.
inline constexpr std::uint32_t kDatasetFormatVersion = 1u;

/// @brief unit 지시자 값의 최대 길이이다.
inline constexpr std::size_t kDatasetMaxUnitLength = 64u;

/// @brief transfer 지시자 값의 최대 길이이다.
inline constexpr std::size_t kDatasetMaxTransferNameLength = 32u;

/// @brief 헤더에 지정자가 없을 때 쓰는 권장 전송 함수 이름이다. 6-B3 기본 프리셋과 같다.
inline constexpr std::string_view kDatasetDefaultTransfer = "blue-red";

// ---------------------------------------------------------------------------
// 오류 분류
// ---------------------------------------------------------------------------

/**
 * @brief 데이터셋 파싱이 보고할 수 있는 오류 코드이다.
 *
 * 부분 성공은 없다. 어떤 값이든 요청 전체를 실패시킨다.
 */
enum class DatasetErrorCode : std::uint8_t {
    None = 0,
    FileNotFound,          ///< 파일이 없다.
    FileUnreadable,        ///< 권한·IO 오류 또는 일반 파일이 아니다.
    FileTooLarge,          ///< 파일 크기 상한을 넘었다.
    UnsupportedFormat,     ///< 지원하지 않는 확장자·헤더 format·버전이다.
    MalformedHeader,       ///< 매직 줄·헤더 구문·키가 잘못됐다.
    MissingRequiredField,  ///< format·dims·scalar 지시자가 없다.
    UnsupportedScalarType, ///< scalar 지시자가 지원 목록 밖이다.
    InvalidDimensions,     ///< 차원이 0이거나 최대 차원을 넘었다.
    DimensionMismatch,     ///< raw 페이로드 길이나 CSV 행·열 수가 차원과 다르다.
    MalformedValue,        ///< CSV 값이나 정수 스칼라 범위가 구문·도메인에 맞지 않다.
    NonFiniteValue,        ///< 샘플에 NaN·Inf가 있다(범위 이상).
    InvalidSpacing,        ///< 복셀 간격이 3개 양의 유한수가 아니다.
    InvalidMetadata,       ///< unit·axes·transfer 지시자 값이 규칙에 맞지 않다.
    MemoryLimitExceeded,   ///< 복셀 수·디코딩 바이트 상한을 넘었다.
    UploadFailed,          ///< GPU 볼륨 업로드를 시작하거나 완료하지 못했다 (6-C2).
    Cancelled,             ///< 요청이 취소·교체로 폐기됐다 (6-C2).
    Count
};

/// @brief 오류를 보고·집계할 때 쓰는 상위 범주이다.
enum class DatasetErrorCategory : std::uint8_t {
    None = 0,
    Io,
    Format,
    Schema,
    Unsupported,
    Data,
    Budget,
    Upload,    ///< GPU 업로드 단계의 실패이다 (6-C2).
    Cancelled, ///< 사용자 취소·교체로 인한 폐기이다 (6-C2).
    Count
};

/// @brief 오류가 발생한 단계이다. 6-C1은 Parse, 6-C2는 Upload을 추가한다.
enum class DatasetStage : std::uint8_t {
    None = 0,
    Parse,
    Upload,
    Count
};

/// @brief 오류의 상위 범주를 반환한다.
[[nodiscard]]
constexpr DatasetErrorCategory categoryOf(DatasetErrorCode code) noexcept {
    switch (code) {
        case DatasetErrorCode::None:
            return DatasetErrorCategory::None;

        case DatasetErrorCode::FileNotFound:
        case DatasetErrorCode::FileUnreadable:
            return DatasetErrorCategory::Io;

        case DatasetErrorCode::FileTooLarge:
        case DatasetErrorCode::MemoryLimitExceeded:
            return DatasetErrorCategory::Budget;

        case DatasetErrorCode::UnsupportedFormat:
        case DatasetErrorCode::MalformedHeader:
            return DatasetErrorCategory::Format;

        case DatasetErrorCode::MissingRequiredField:
            return DatasetErrorCategory::Schema;

        case DatasetErrorCode::UnsupportedScalarType:
            return DatasetErrorCategory::Unsupported;

        case DatasetErrorCode::InvalidDimensions:
        case DatasetErrorCode::DimensionMismatch:
        case DatasetErrorCode::MalformedValue:
        case DatasetErrorCode::NonFiniteValue:
        case DatasetErrorCode::InvalidSpacing:
        case DatasetErrorCode::InvalidMetadata:
            return DatasetErrorCategory::Data;

        case DatasetErrorCode::UploadFailed:
            return DatasetErrorCategory::Upload;

        case DatasetErrorCode::Cancelled:
            return DatasetErrorCategory::Cancelled;

        case DatasetErrorCode::Count:
            break;
    }

    return DatasetErrorCategory::None;
}

/// @brief 오류 코드를 로그·메시지 키로 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetErrorCode code) noexcept {
    switch (code) {
        case DatasetErrorCode::None:
            return "none";
        case DatasetErrorCode::FileNotFound:
            return "file_not_found";
        case DatasetErrorCode::FileUnreadable:
            return "file_unreadable";
        case DatasetErrorCode::FileTooLarge:
            return "file_too_large";
        case DatasetErrorCode::UnsupportedFormat:
            return "unsupported_format";
        case DatasetErrorCode::MalformedHeader:
            return "malformed_header";
        case DatasetErrorCode::MissingRequiredField:
            return "missing_required_field";
        case DatasetErrorCode::UnsupportedScalarType:
            return "unsupported_scalar_type";
        case DatasetErrorCode::InvalidDimensions:
            return "invalid_dimensions";
        case DatasetErrorCode::DimensionMismatch:
            return "dimension_mismatch";
        case DatasetErrorCode::MalformedValue:
            return "malformed_value";
        case DatasetErrorCode::NonFiniteValue:
            return "non_finite_value";
        case DatasetErrorCode::InvalidSpacing:
            return "invalid_spacing";
        case DatasetErrorCode::InvalidMetadata:
            return "invalid_metadata";
        case DatasetErrorCode::MemoryLimitExceeded:
            return "memory_limit_exceeded";
        case DatasetErrorCode::UploadFailed:
            return "upload_failed";
        case DatasetErrorCode::Cancelled:
            return "cancelled";
        case DatasetErrorCode::Count:
            break;
    }

    return "unknown";
}

/// @brief 오류 범주를 로그에 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetErrorCategory category) noexcept {
    switch (category) {
        case DatasetErrorCategory::None:
            return "none";
        case DatasetErrorCategory::Io:
            return "io";
        case DatasetErrorCategory::Format:
            return "format";
        case DatasetErrorCategory::Schema:
            return "schema";
        case DatasetErrorCategory::Unsupported:
            return "unsupported";
        case DatasetErrorCategory::Data:
            return "data";
        case DatasetErrorCategory::Budget:
            return "budget";
        case DatasetErrorCategory::Upload:
            return "upload";
        case DatasetErrorCategory::Cancelled:
            return "cancelled";
        case DatasetErrorCategory::Count:
            break;
    }

    return "unknown";
}

/// @brief 오류 단계를 로그에 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetStage stage) noexcept {
    switch (stage) {
        case DatasetStage::None:
            return "none";
        case DatasetStage::Parse:
            return "parse";
        case DatasetStage::Upload:
            return "upload";
        case DatasetStage::Count:
            break;
    }

    return "unknown";
}

/**
 * @brief 오류가 세션을 망가뜨리지 않고 복구 가능한지 반환한다 (6-C1 규칙).
 *
 * 6-C1의 파싱 오류는 모두 "다른 데이터셋을 요청하거나 파일을 고쳐 다시 요청하면
 * 계속 진행할 수 있다"는 의미에서 복구 가능하다. None은 오류가 아니다.
 */
[[nodiscard]]
constexpr bool isRecoverable(DatasetErrorCode code) noexcept {
    return code != DatasetErrorCode::None;
}

/**
 * @brief 구조적 데이터셋 오류 값이다 (§2.1 DatasetError 계약).
 *
 * 코드·단계·메시지 키·복구 가능 여부를 한 값으로 담는다. 상세 문자열은
 * 파싱 결과/로그의 detail로 따로 전달한다.
 */
struct DatasetError {
    DatasetErrorCode code{DatasetErrorCode::None};
    DatasetStage stage{DatasetStage::None};

    [[nodiscard]]
    friend constexpr bool operator==(const DatasetError&, const DatasetError&) noexcept = default;

    [[nodiscard]]
    constexpr bool ok() const noexcept {
        return code == DatasetErrorCode::None;
    }

    [[nodiscard]]
    constexpr explicit operator bool() const noexcept {
        return !ok();
    }

    /// @brief UI·로그 메시지 키이다. 코드의 짧은 이름과 같다.
    [[nodiscard]]
    constexpr std::string_view messageKey() const noexcept {
        return toString(code);
    }

    /// @brief 같은 요청을 다시 시도하거나 다른 파일을 요청해 복구할 수 있는지 반환한다.
    [[nodiscard]]
    constexpr bool recoverable() const noexcept {
        return isRecoverable(code);
    }
};

// ---------------------------------------------------------------------------
// 입력 상한
// ---------------------------------------------------------------------------

/**
 * @brief 6-C1이 받아들이는 데이터셋 입력 상한이다.
 *
 * 상한 초과는 요청 전체를 실패시킨다. 기본값은 6-C4 측정 전 기준선이며,
 * 측정 결과에 따라 이 구조체와 계약 문서를 같은 커밋에서 갱신한다.
 */
struct DatasetLimits {
    /// @brief 데이터셋 파일 하나의 최대 바이트 수이다.
    std::uint64_t maxFileBytes = 64ull * 1024ull * 1024ull;

    /// @brief 각 축의 최대 복셀 수이다.
    std::uint32_t maxDimension = 1024u;

    /// @brief 전체 복셀 수 상한이다.
    std::uint64_t maxVoxels = 16ull * 1024ull * 1024ull;

    /// @brief float32 샘플로 펼친 CPU 데이터의 최대 바이트 수이다.
    std::uint64_t maxDecodedBytes = 64ull * 1024ull * 1024ull;

    /// @brief 매직 줄을 포함한 헤더 영역의 최대 바이트 수이다.
    std::uint32_t maxHeaderBytes = 1024u;

    /// @brief 매직 줄을 포함한 최대 헤더 줄 수이다.
    std::uint32_t maxHeaderLines = 16u;
};

/// @brief 6-C1 입력 상한의 기본값이다.
inline constexpr DatasetLimits kDatasetLimits{};

// ---------------------------------------------------------------------------
// 메타데이터
// ---------------------------------------------------------------------------

/// @brief 3축 복셀 수의 곱이다. 호출자가 한도 검사를 마친 뒤 쓴다.
[[nodiscard]]
constexpr std::uint64_t datasetVoxelCount(std::uint32_t x, std::uint32_t y, std::uint32_t z) noexcept {
    return static_cast<std::uint64_t>(x) * static_cast<std::uint64_t>(y) * static_cast<std::uint64_t>(z);
}

/**
 * @brief 파싱 결과에서 산출하는 데이터셋 서술이다 (§2.1 DatasetMetadata).
 *
 * 같은 입력 바이트에서 항상 같은 값이 나온다(결정적). 렌더러/GPU 타입을 참조하지
 * 않는다. 6-C2 업로드와 6-D Dataset Browser·Inspector가 이 값을 표시·검증한다.
 */
struct DatasetMetadata {
    /// @brief 원본 파일 경로이다.
    std::filesystem::path sourcePath{};

    /// @brief 파일 형식이다.
    DatasetFormat format{DatasetFormat::Raw3};

    /// @brief 3축 복셀 수(x, y, z)이다.
    std::array<std::uint32_t, 3> dims{1u, 1u, 1u};

    /// @brief 원본 스칼라 저장 형식이다.
    DatasetScalarType scalarType{DatasetScalarType::Float32};

    /// @brief 값 채널 수이다. 6-C1 스칼라 볼륨은 항상 1이다.
    std::uint32_t channels{1u};

    /// @brief 유효 범위의 최솟값이다. 모든 샘플이 유한하므로 최소·최대가 곧 유효 범위다.
    float valueMin{0.0f};

    /// @brief 유효 범위의 최댓값이다.
    float valueMax{0.0f};

    /// @brief 축별 복셀 간격(물리 단위)이다. 헤더에 없으면 1,1,1이다.
    std::array<float, 3> voxelSpacing{1.0f, 1.0f, 1.0f};

    /// @brief 물리 단위 문자열이다. 헤더에 없으면 빈 문자열(무단위)이다.
    std::string unit{};

    /// @brief 값 나열(축) 순서이다.
    DatasetAxisOrder axisOrder{DatasetAxisOrder::Xyz};

    /// @brief 좌표계 규약이다. 6-C1은 오른손·Y 위만 지원한다.
    DatasetCoordinateSystem coordinateSystem{DatasetCoordinateSystem::RightHandedYUp};

    /// @brief 권장 전송 함수/컬러맵 이름이다. 6-C3 프리셋 이름과 맞춘다.
    std::string recommendedTransfer{std::string{kDatasetDefaultTransfer}};

    /// @brief 헤더 버전이다.
    std::uint32_t formatVersion{kDatasetFormatVersion};

    /// @brief 파일 전체 바이트 수(헤더 포함)이다.
    std::uint64_t fileBytes{0};

    /// @brief 파일 전체 바이트의 FNV-1a 64 해시이다. 동일 입력 판정에 쓴다.
    std::uint64_t contentHash{0};

    /// @brief 전체 복셀 수이다.
    [[nodiscard]]
    std::uint64_t voxelCount() const noexcept {
        return datasetVoxelCount(dims[0], dims[1], dims[2]);
    }

    /// @brief 최소·최대 사이의 폭이다. 상수 데이터면 0이다.
    [[nodiscard]]
    float valueSpan() const noexcept {
        return valueMax - valueMin;
    }

    /// @brief 결정성 비교용 동등 비교이다.
    [[nodiscard]]
    bool operator==(const DatasetMetadata&) const = default;
};

// ---------------------------------------------------------------------------
// 데이터셋 생애주기·상태 스냅숏 (6-C2)
// ---------------------------------------------------------------------------

/// @brief 데이터셋 요청의 안정적 식별자이다. 0은 무효 식별자이다.
struct DatasetId {
    /// @brief 1부터 단조 증가하는 요청 번호이다.
    std::uint64_t value{0};

    [[nodiscard]]
    constexpr bool valid() const noexcept {
        return value != 0;
    }

    [[nodiscard]]
    friend constexpr bool operator==(const DatasetId&, const DatasetId&) noexcept = default;
};

/// @brief 요청·교체·취소를 구분하는 세대 번호이다. 교체 때마다 1 증가한다.
using DatasetGeneration = std::uint64_t;

/**
 * @brief 데이터셋 요청의 생애주기 상태이다 (§2.1 DatasetState).
 *
 * 정상 경로는 Idle → Queued → Loading → Uploading → Ready이고, 실패·취소는
 * Failed·Cancelled로 끝난다. 교체 중 이전 활성 데이터셋은 Ready 상태 그대로
 * 남고, 새 요청이 Ready가 되면 활성 데이터셋이 바뀐다.
 */
enum class DatasetState : std::uint8_t {
    Idle = 0,     ///< 요청이 없다.
    Queued,       ///< 요청을 받아 worker 제출을 기다린다.
    Loading,      ///< worker가 파일을 읽고 파싱한다.
    Uploading,    ///< CPU 데이터를 프레임 예산 안에서 GPU 볼륨으로 올린다.
    Ready,        ///< 업로드가 끝나 활성 데이터셋이 됐다.
    Failed,       ///< 구조적 오류로 실패했다.
    Cancelled,    ///< 취소·교체·stale 완료로 폐기됐다.
    Count,
};

/// @brief 상태를 로그·리포트 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetState state) noexcept {
    switch (state) {
        case DatasetState::Idle:
            return "idle";
        case DatasetState::Queued:
            return "queued";
        case DatasetState::Loading:
            return "loading";
        case DatasetState::Uploading:
            return "uploading";
        case DatasetState::Ready:
            return "ready";
        case DatasetState::Failed:
            return "failed";
        case DatasetState::Cancelled:
            return "cancelled";
        case DatasetState::Count:
            break;
    }
    return "unknown";
}

/**
 * @brief 한 데이터셋 요청의 읽기 전용 상태 스냅숏이다 (§2.1).
 *
 * UI·렌더러 타입을 참조하지 않는다. 로그·CLI·헤드리스·리포트가 같은 코드와
 * 의미를 공유한다. 진행률은 분모를 알 때만 `progressKnown`이 참이다.
 */
struct DatasetStatus {
    /// @brief 요청 식별자이다. 무효면 상태소 Idle이다.
    DatasetId id{};

    /// @brief 요청 세대 번호이다.
    DatasetGeneration generation{0};

    /// @brief 현재 생애주기 상태이다.
    DatasetState state{DatasetState::Idle};

    /// @brief 진행 중인 단계이다. Idle·Queued는 None이다.
    DatasetStage stage{DatasetStage::None};

    /// @brief 요청한 파일 경로이다.
    std::string sourcePath{};

    /// @brief 파싱이 끝났으면 메타데이터를 담는다.
    std::optional<DatasetMetadata> metadata{};

    /// @brief 진행률을 알 수 있는지 여부이다.
    bool progressKnown{false};

    /// @brief 0 이상 1 이하의 진행률이다. 모르면 0이다.
    float progress{0.0f};

    /// @brief 읽은 파일 바이트 수이다.
    std::uint64_t readBytes{0};

    /// @brief 예상 파일 바이트 수이다. 모르면 0이다.
    std::uint64_t totalBytes{0};

    /// @brief GPU로 올린 바이트 수이다.
    std::uint64_t uploadedBytes{0};

    /// @brief GPU로 올릴 전체 볼륨 바이트 수이다. 업로드 전에는 0이다.
    std::uint64_t totalUploadBytes{0};

    /// @brief Failed·Cancelled이면 원인 오류이다. 그 외에는 None이다.
    DatasetError error{};

    /// @brief 스냅숏 비교용 동등 비교이다.
    [[nodiscard]]
    bool operator==(const DatasetStatus&) const = default;
};

/// @brief 형식을 헤더·로그 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetFormat format) noexcept {
    switch (format) {
        case DatasetFormat::Raw3:
            return "raw3";
        case DatasetFormat::Csv:
            return "csv";
        case DatasetFormat::Count:
            break;
    }
    return "unknown";
}

/// @brief 스칼라 타입을 헤더·로그 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetScalarType type) noexcept {
    switch (type) {
        case DatasetScalarType::UInt8:
            return "uint8";
        case DatasetScalarType::UInt16:
            return "uint16";
        case DatasetScalarType::Int16:
            return "int16";
        case DatasetScalarType::Float32:
            return "float32";
        case DatasetScalarType::Count:
            break;
    }
    return "unknown";
}

/// @brief 축 순서를 헤더·로그 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetAxisOrder order) noexcept {
    switch (order) {
        case DatasetAxisOrder::Xyz:
            return "xyz";
        case DatasetAxisOrder::Count:
            break;
    }
    return "unknown";
}

/// @brief 좌표계를 로그 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(DatasetCoordinateSystem system) noexcept {
    switch (system) {
        case DatasetCoordinateSystem::RightHandedYUp:
            return "right-handed-y-up";
        case DatasetCoordinateSystem::Count:
            break;
    }
    return "unknown";
}

} // namespace nxt::assets::dataset
