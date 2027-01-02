#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace nxt::assets::dataset {

// ---------------------------------------------------------------------------
// 중립 데이터·시각화 파라미터 계약 (6-C5)
// ---------------------------------------------------------------------------

/// @brief 데이터·시각화 파라미터 식별자이다. 직렬화·Property adapter는 key를 쓴다.
enum class DataParameterId : std::uint8_t {
    NormalizationMin = 0,
    NormalizationMax,
    NormalizationClamp,
    NormalizationGamma,
    TransferFunctionPreset,
    ColormapPreset,
    VolumeSize,
    RayMarchSteps,
    RayMarchMaxDistance,
    DensityScale,
    Absorption,
    Scattering,
    ClippingEnabled,
    ClippingPlaneNormal,
    ClippingPlaneDistance,
    ClippingBoxMin,
    ClippingBoxMax,
    SamplingQuality,
    Count,
};

inline constexpr std::size_t kDataParameterCount = static_cast<std::size_t>(DataParameterId::Count);

/// @brief 파라미터 값 타입이다. 7-A7 Property 타입과의 변환은 adapter가 한다.
enum class DataParameterType : std::uint8_t {
    Bool = 0,
    Int,
    Float,
    Float3,
    Enum,
    Count,
};

/// @brief 파라미터 적용 시점 분류이다 (phase7 §2.4, phase6 §2.1).
enum class DataParameterApplyClass : std::uint8_t {
    Live = 0,
    Rebuild,
    SimRestart,
    ProcessRestart,
    Count,
};

using DataParameterApplyTiming = DataParameterApplyClass;

/// @brief 파라미터 값이다. Enum·참조 문자열은 string으로 표현한다.
using DataParameterVec3 = std::array<double, 3>;
using DataParameterValue = std::variant<bool, std::int64_t, double, DataParameterVec3, std::string>;

/// @brief 파라미터 검증·파싱·상태 오류 코드이다.
enum class DataParameterErrorCode : std::uint8_t {
    None = 0,
    UnknownParameter,
    TypeMismatch,
    NonFiniteValue,
    OutOfRange,
    InvalidEnum,
    InvalidRange,
    InvalidVector,
    InvalidBox,
    ParseError,
    VersionMismatch,
    ApplyRejected,
    Count,
};

/// @brief 파라미터 오류 값이다. 실패한 파라미터 id/key를 함께 남긴다.
struct DataParameterError {
    DataParameterErrorCode code{DataParameterErrorCode::None};
    DataParameterId id{DataParameterId::Count};
    std::string key{};

    [[nodiscard]]
    friend bool operator==(const DataParameterError&, const DataParameterError&) = default;

    [[nodiscard]]
    bool ok() const noexcept {
        return code == DataParameterErrorCode::None;
    }

    [[nodiscard]]
    explicit operator bool() const noexcept {
        return !ok();
    }

    [[nodiscard]]
    std::string_view messageKey() const noexcept;

    [[nodiscard]]
    bool recoverable() const noexcept {
        return code != DataParameterErrorCode::None;
    }
};

/// @brief 수치·정수 파라미터의 허용 범위이다.
struct DataParameterRange {
    bool bounded{false};
    double minValue{0.0};
    double maxValue{0.0};
};

/// @brief 파라미터 하나의 중립 서술이다. 데이터 계층은 UI 타입을 모른다.
struct DataParameterDescriptor {
    DataParameterId id{DataParameterId::Count};
    std::string_view key{};
    std::string_view labelKey{};
    std::string_view description{};
    DataParameterType type{DataParameterType::Bool};
    DataParameterApplyClass applyClass{DataParameterApplyClass::Live};
    std::string_view unit{};
    DataParameterRange range{};
    std::span<const std::string_view> options{};
    DataParameterValue defaultValue{false};
};

[[nodiscard]]
constexpr std::string_view toString(DataParameterId id) noexcept {
    switch (id) {
        case DataParameterId::NormalizationMin:
            return "normalization_min";
        case DataParameterId::NormalizationMax:
            return "normalization_max";
        case DataParameterId::NormalizationClamp:
            return "normalization_clamp";
        case DataParameterId::NormalizationGamma:
            return "normalization_gamma";
        case DataParameterId::TransferFunctionPreset:
            return "transfer_function_preset";
        case DataParameterId::ColormapPreset:
            return "colormap_preset";
        case DataParameterId::VolumeSize:
            return "volume_size";
        case DataParameterId::RayMarchSteps:
            return "ray_march_steps";
        case DataParameterId::RayMarchMaxDistance:
            return "ray_march_max_distance";
        case DataParameterId::DensityScale:
            return "density_scale";
        case DataParameterId::Absorption:
            return "absorption";
        case DataParameterId::Scattering:
            return "scattering";
        case DataParameterId::ClippingEnabled:
            return "clipping_enabled";
        case DataParameterId::ClippingPlaneNormal:
            return "clipping_plane_normal";
        case DataParameterId::ClippingPlaneDistance:
            return "clipping_plane_distance";
        case DataParameterId::ClippingBoxMin:
            return "clipping_box_min";
        case DataParameterId::ClippingBoxMax:
            return "clipping_box_max";
        case DataParameterId::SamplingQuality:
            return "sampling_quality";
        case DataParameterId::Count:
            break;
    }
    return "unknown";
}

[[nodiscard]]
constexpr std::string_view toString(DataParameterType type) noexcept {
    switch (type) {
        case DataParameterType::Bool:
            return "bool";
        case DataParameterType::Int:
            return "int";
        case DataParameterType::Float:
            return "float";
        case DataParameterType::Float3:
            return "float3";
        case DataParameterType::Enum:
            return "enum";
        case DataParameterType::Count:
            break;
    }
    return "unknown";
}

[[nodiscard]]
constexpr std::string_view toString(DataParameterApplyClass applyClass) noexcept {
    switch (applyClass) {
        case DataParameterApplyClass::Live:
            return "live";
        case DataParameterApplyClass::Rebuild:
            return "rebuild";
        case DataParameterApplyClass::SimRestart:
            return "sim-restart";
        case DataParameterApplyClass::ProcessRestart:
            return "process-restart";
        case DataParameterApplyClass::Count:
            break;
    }
    return "unknown";
}

[[nodiscard]]
constexpr std::string_view toString(DataParameterErrorCode code) noexcept {
    switch (code) {
        case DataParameterErrorCode::None:
            return "none";
        case DataParameterErrorCode::UnknownParameter:
            return "unknown_parameter";
        case DataParameterErrorCode::TypeMismatch:
            return "type_mismatch";
        case DataParameterErrorCode::NonFiniteValue:
            return "non_finite_value";
        case DataParameterErrorCode::OutOfRange:
            return "out_of_range";
        case DataParameterErrorCode::InvalidEnum:
            return "invalid_enum";
        case DataParameterErrorCode::InvalidRange:
            return "invalid_range";
        case DataParameterErrorCode::InvalidVector:
            return "invalid_vector";
        case DataParameterErrorCode::InvalidBox:
            return "invalid_box";
        case DataParameterErrorCode::ParseError:
            return "parse_error";
        case DataParameterErrorCode::VersionMismatch:
            return "version_mismatch";
        case DataParameterErrorCode::ApplyRejected:
            return "apply_rejected";
        case DataParameterErrorCode::Count:
            break;
    }
    return "unknown";
}

/// @brief 모든 파라미터 서술의 단일 출처이다. 선언 순서는 DataParameterId 순서와 같다.
[[nodiscard]]
std::span<const DataParameterDescriptor> dataParameterDescriptors() noexcept;

/// @brief id로 파라미터 서술을 찾는다. 없으면 nullptr이다.
[[nodiscard]]
const DataParameterDescriptor* findDataParameterDescriptor(DataParameterId id) noexcept;

/// @brief 직렬화 키로 파라미터 서술을 찾는다. 없으면 nullptr이다.
[[nodiscard]]
const DataParameterDescriptor* findDataParameterDescriptorByKey(std::string_view key) noexcept;

/// @brief 파라미터 기본값을 반환한다.
[[nodiscard]]
DataParameterValue defaultDataParameterValue(DataParameterId id);

/// @brief 파라미터 값 하나를 서술의 타입·범위·옵션 규칙으로 검증한다.
[[nodiscard]]
DataParameterError validateDataParameterValue(const DataParameterDescriptor& descriptor,
                                              const DataParameterValue& value) noexcept;

/// @brief 파라미터 값 텍스트를 서술 타입에 맞게 해석한다. CLI·직렬화 공용 경로이다.
[[nodiscard]]
DataParameterError parseDataParameterValue(const DataParameterDescriptor& descriptor, std::string_view text,
                                           DataParameterValue& out) noexcept;

/// @brief 파라미터 값을 사람이 읽고 직렬화할 수 있는 결정적 문자열로 바꾼다.
[[nodiscard]]
std::string formatDataParameterValue(const DataParameterValue& value);

struct DataParameterParseResult;

/**
 * @brief 파라미터 값 묶음이다.
 *
 * 기본 생성 시 모든 파라미터가 서술 기본값으로 채워진다. set()은 값 하나와
 * 교차 필드(정규화 범위 min<max, 클리핑 박스 min<=max)를 검증하고 실패하면
 * 기존 상태를 바꾸지 않는다.
 */
class DataParameterState final {
public:
    DataParameterState();

    void reset() noexcept;

    [[nodiscard]]
    DataParameterError get(DataParameterId id, DataParameterValue& out) const noexcept;

    [[nodiscard]]
    DataParameterError getByKey(std::string_view key, DataParameterValue& out) const noexcept;

    [[nodiscard]]
    const DataParameterValue& value(DataParameterId id) const noexcept;

    [[nodiscard]]
    DataParameterError set(DataParameterId id, const DataParameterValue& value);

    [[nodiscard]]
    DataParameterError setByKey(std::string_view key, const DataParameterValue& value);

    [[nodiscard]]
    friend bool operator==(const DataParameterState&, const DataParameterState&) = default;

private:
    friend DataParameterParseResult parseDataParameterState(std::string_view text);

    std::array<DataParameterValue, kDataParameterCount> values_{};
};

/// @brief 상태 전체를 검증한다. 교차 필드와 모든 서술 제약을 확인한다.
[[nodiscard]]
DataParameterError validateDataParameterState(const DataParameterState& state) noexcept;

/// @brief 파라미터 상태를 결정적 `key=value` 텍스트로 직렬화한다.
[[nodiscard]]
std::string serializeDataParameterState(const DataParameterState& state);

/// @brief 로그 한 줄용 `key=value key=value ...` 문자열을 만든다.
[[nodiscard]]
std::string formatDataParameterStateInline(const DataParameterState& state);

/// @brief 직렬화 문자열 파싱 결과이다.
struct DataParameterParseResult {
    DataParameterError error{};
    DataParameterState state{};

    [[nodiscard]]
    bool ok() const noexcept {
        return error.ok();
    }
};

/// @brief `nxt-data-parameters 1` 텍스트를 파싱·검증한다.
[[nodiscard]]
DataParameterParseResult parseDataParameterState(std::string_view text);

/**
 * @brief 7-A7 PropertyRegistry가 소비할 중립 provider 어댑터이다 (6-C5).
 *
 * descriptor·값 읽기·검증·쓰기를 제공하며 Editor/UI 타입을 포함하지 않는다.
 * apply callback이 있으면 검증된 변경을 엔진 apply 경로로 넘기고, callback이
 * 오류를 반환하면 상태를 바꾸지 않는다. callback이 없으면 중립 상태 저장소로만
 * 동작한다(헤드리스·직렬화·테스트용).
 */
class DataParameterProvider final {
public:
    using ApplyCallback = std::function<DataParameterError(DataParameterId, const DataParameterValue&)>;

    DataParameterProvider() = default;
    explicit DataParameterProvider(DataParameterState state, ApplyCallback callback = {});

    [[nodiscard]]
    std::span<const DataParameterDescriptor> descriptors() const noexcept {
        return dataParameterDescriptors();
    }

    [[nodiscard]]
    const DataParameterState& state() const noexcept {
        return state_;
    }

    [[nodiscard]]
    DataParameterError read(DataParameterId id, DataParameterValue& out) const noexcept;

    [[nodiscard]]
    DataParameterError readByKey(std::string_view key, DataParameterValue& out) const noexcept;

    [[nodiscard]]
    DataParameterError write(DataParameterId id, const DataParameterValue& value);

    [[nodiscard]]
    DataParameterError writeByKey(std::string_view key, const DataParameterValue& value);

    /// @brief callback 없이 검증된 값만 동기화한다. 엔진 초기화·완료 후 상태 반영용이다.
    [[nodiscard]]
    DataParameterError sync(DataParameterId id, const DataParameterValue& value);

    void setApplyCallback(ApplyCallback callback) {
        callback_ = std::move(callback);
    }

private:
    DataParameterState state_{};
    ApplyCallback callback_{};
};

} // namespace nxt::assets::dataset
