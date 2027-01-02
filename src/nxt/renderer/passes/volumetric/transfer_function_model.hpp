#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nxt::renderer {

/// @brief 전송 함수 1D LUT 기본 해상도이다 (6-C3).
inline constexpr std::uint32_t kTransferFunctionDefaultLutWidth = 256u;

/// @brief 전송 함수 LUT 해상도 하한이다.
inline constexpr std::uint32_t kTransferFunctionMinLutWidth = 16u;

/// @brief 전송 함수 LUT 해상도 상한이다.
inline constexpr std::uint32_t kTransferFunctionMaxLutWidth = 1024u;

/// @brief LUT 텍셀 채널 수이다 (RGB=색, A=투명도).
inline constexpr std::uint32_t kTransferFunctionChannels = 4u;

/// @brief LUT 텍셀 하나의 바이트 수이다 (RGBA32F).
inline constexpr std::uint32_t kTransferFunctionTexelBytes =
    kTransferFunctionChannels * static_cast<std::uint32_t>(sizeof(float));

/// @brief 전송 함수 제어점 최소 개수이다.
inline constexpr std::size_t kTransferFunctionMinControlPoints = 2u;

/// @brief 전송 함수 제어점 최대 개수이다.
inline constexpr std::size_t kTransferFunctionMaxControlPoints = 32u;

static_assert(kTransferFunctionMinLutWidth <= kTransferFunctionDefaultLutWidth,
              "default transfer function LUT width must be within the supported range.");
static_assert(kTransferFunctionDefaultLutWidth <= kTransferFunctionMaxLutWidth,
              "default transfer function LUT width must be within the supported range.");
static_assert(kTransferFunctionTexelBytes == 16u, "RGBA32F texel must be 16 bytes.");

/// @brief 미리 정의된 컬러맵 프리셋이다 (6-C3).
enum class ColormapPreset : std::uint8_t {
    BlueRed = 0, ///< 낮은 밀도 파랑 → 높은 밀도 빨강 발산 매핑이다.
    Blackbody,   ///< 검정 → 빨강 → 노랑 → 흰색 흑체 복사 근사이다.
    Grayscale,   ///< 무채색 밀도 램프이다.
    Viridis,     ///< 어두운 보라 → 청록 → 노랑 연속 매핑이다.
    Count,
};

/// @brief 컬러맵 프리셋 수이다.
inline constexpr std::uint32_t kColormapPresetCount = static_cast<std::uint32_t>(ColormapPreset::Count);

/// @brief 미리 정의된 전송 함수 프리셋이다 (6-C3).
///        기존 6-B3 프리셋 순서(0..3)를 유지하고 의료/과학 프리셋을 뒤에 추가한다.
enum class TransferFunctionPreset : std::uint8_t {
    Texel = 0,  ///< 6-B2 원본 매핑: 색은 볼륨 텍스처 GBA, 알파는 밀도 직선 램프이다.
    BlueRed,    ///< 밀도를 파랑→빨강 발산 컬러맵으로 매핑한다.
    Blackbody,  ///< 밀도를 흑체 복사(검정→빨강→노랑→흰색)로 매핑한다.
    Grayscale,  ///< 밀도를 무채색 램프로 매핑한다.
    Bone,       ///< 높은 밀도의 뼈 구조를 밝게 강조한다.
    SoftTissue, ///< 중간 밀도 연조직을 부드럽게 강조한다.
    Air,        ///< 낮은 밀도 공기 구간을 옅게 강조한다.
    Count,
};

/// @brief 전송 함수 프리셋 수이다.
inline constexpr std::uint32_t kTransferFunctionPresetCount = static_cast<std::uint32_t>(TransferFunctionPreset::Count);

/// @brief 전송 함수 오류 코드이다.
enum class TransferFunctionErrorCode : std::uint8_t {
    None = 0,
    InvalidRange,         ///< 정규화 범위가 유한하지 않거나 max <= min이다.
    InvalidLutWidth,      ///< LUT 해상도가 지원 범위 밖이다.
    TooFewControlPoints,  ///< 제어점이 최소 개수보다 적다.
    TooManyControlPoints, ///< 제어점이 최대 개수보다 많다.
    ControlPointPosition, ///< 제어점 위치가 [0,1] 밖이다.
    ControlPointOrder,    ///< 제어점 위치가 오름차순이 아니다(중복 포함).
    ControlPointOpacity,  ///< 제어점 투명도가 [0,1] 밖이다.
    NonFiniteValue,       ///< 범위·위치·투명도 중 NaN·Inf가 있다.
    UnknownColormap,      ///< 알 수 없는 컬러맵 프리셋 값이다.
    UnknownPreset,        ///< 알 수 없는 전송 함수 프리셋 값이다.
    ParseError,           ///< 직렬화 문자열 해석에 실패했다.
    Count,
};

/// @brief 전송 함수 모델의 검증·파싱 오류 값이다.
struct TransferFunctionError {
    TransferFunctionErrorCode code{TransferFunctionErrorCode::None};

    [[nodiscard]]
    friend constexpr bool operator==(const TransferFunctionError&, const TransferFunctionError&) noexcept = default;

    [[nodiscard]]
    constexpr bool ok() const noexcept {
        return code == TransferFunctionErrorCode::None;
    }

    [[nodiscard]]
    constexpr explicit operator bool() const noexcept {
        return !ok();
    }

    /// @brief 로그·UI 메시 키이다.
    [[nodiscard]]
    constexpr std::string_view messageKey() const noexcept {
        switch (code) {
            case TransferFunctionErrorCode::None:
                return "none";
            case TransferFunctionErrorCode::InvalidRange:
                return "invalid_range";
            case TransferFunctionErrorCode::InvalidLutWidth:
                return "invalid_lut_width";
            case TransferFunctionErrorCode::TooFewControlPoints:
                return "too_few_control_points";
            case TransferFunctionErrorCode::TooManyControlPoints:
                return "too_many_control_points";
            case TransferFunctionErrorCode::ControlPointPosition:
                return "control_point_position";
            case TransferFunctionErrorCode::ControlPointOrder:
                return "control_point_order";
            case TransferFunctionErrorCode::ControlPointOpacity:
                return "control_point_opacity";
            case TransferFunctionErrorCode::NonFiniteValue:
                return "non_finite_value";
            case TransferFunctionErrorCode::UnknownColormap:
                return "unknown_colormap";
            case TransferFunctionErrorCode::UnknownPreset:
                return "unknown_preset";
            case TransferFunctionErrorCode::ParseError:
                return "parse_error";
            case TransferFunctionErrorCode::Count:
                break;
        }
        return "unknown";
    }

    /// @brief 다른 모델을 제출하거나 값을 고쳐 복구할 수 있는지 반환한다.
    [[nodiscard]]
    constexpr bool recoverable() const noexcept {
        return code != TransferFunctionErrorCode::None;
    }
};

/// @brief 오류 코드를 로그 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(TransferFunctionErrorCode code) noexcept {
    return TransferFunctionError{.code = code}.messageKey();
}

/// @brief 과학 데이터 값을 [0,1] 확률값으로 정규화하는 범위이다.
struct TransferFunctionRange {
    /// @brief 입력 최솟값이다.
    float minValue = 0.0f;

    /// @brief 입력 최댓값이다. minValue보다 커야 한다.
    float maxValue = 1.0f;

    [[nodiscard]]
    friend constexpr bool operator==(const TransferFunctionRange&, const TransferFunctionRange&) noexcept = default;
};

/// @brief 정규화된 위치 [0,1]에서 투명도를 지정하는 제어점이다 (6-C3).
struct TransferFunctionControlPoint {
    /// @brief 정규화 도메인 위치이다. 0 이상 1 이하이고 오름차순이어야 한다.
    float position = 0.0f;

    /// @brief 해당 위치의 투명도이다. 0 이상 1 이하이다.
    float opacity = 0.0f;

    [[nodiscard]]
    friend constexpr bool operator==(const TransferFunctionControlPoint&,
                                     const TransferFunctionControlPoint&) noexcept = default;
};

/// @brief 컬러맵·제어점·범위·LUT 해상도를 묶은 전송 함수 데이터 모델이다 (6-C3).
struct TransferFunctionModel {
    /// @brief 과학 데이터 스칼라 값을 [0,1]로 정규화하는 범위이다.
    TransferFunctionRange range{};

    /// @brief 1D LUT 해상도(텍셀 수)이다.
    std::uint32_t lutWidth = kTransferFunctionDefaultLutWidth;

    /// @brief 색을 결정하는 컬러맵 프리셋이다.
    ColormapPreset colormap = ColormapPreset::BlueRed;

    /// @brief 위치 오름차순 제어점 목록이다.
    std::vector<TransferFunctionControlPoint> controlPoints{};

    /// @brief true이면 셰이더가 색을 볼륨 텍스처 GBA에서 읽는다 (texel 프리셋).
    bool texelColor = false;

    [[nodiscard]]
    friend bool operator==(const TransferFunctionModel&, const TransferFunctionModel&) = default;
};

/// @brief 생성된 1D LUT와 결정적 해시이다.
struct TransferFunctionLut {
    /// @brief LUT 텍셀 수이다.
    std::uint32_t width{0};

    /// @brief width * 4 RGBA float 배열이다.
    std::vector<float> texels{};

    /// @brief texels의 FNV-1a 64 해시이다.
    std::uint64_t hash{0};

    [[nodiscard]]
    friend bool operator==(const TransferFunctionLut&, const TransferFunctionLut&) = default;
};

/// @brief LUT 생성 결과이다.
struct TransferFunctionLutResult {
    TransferFunctionError error{};
    TransferFunctionLut lut{};

    [[nodiscard]]
    bool ok() const noexcept {
        return error.ok();
    }
};

/// @brief 전송 함수 모델 직렬화 문자열 파싱 결과이다.
struct TransferFunctionParseResult {
    TransferFunctionError error{};
    TransferFunctionModel model{};

    [[nodiscard]]
    bool ok() const noexcept {
        return error.ok();
    }
};

/// @brief 컬러맵 프리셋 이름을 로그·직렬화 문자열로 바꾼다.
[[nodiscard]]
const char* colormapPresetName(ColormapPreset preset) noexcept;

/// @brief 이름으로 컬러맵 프리셋을 찾는다. 없으면 nullopt이다.
[[nodiscard]]
std::optional<ColormapPreset> colormapPresetFromName(std::string_view name) noexcept;

/// @brief 전송 함수 프리셋 이름을 로그·CLI 문자열로 바꾼다.
[[nodiscard]]
const char* transferFunctionPresetName(TransferFunctionPreset preset) noexcept;

/// @brief 이름으로 전송 함수 프리셋을 찾는다. 없으면 nullopt이다.
[[nodiscard]]
std::optional<TransferFunctionPreset> transferFunctionPresetFromName(std::string_view name) noexcept;

/// @brief 전송 함수 프리셋을 직렬화 키로 바꾼다 (예: `nxt.tf.bone`).
[[nodiscard]]
std::string_view transferFunctionPresetKey(TransferFunctionPreset preset) noexcept;

/// @brief 직렬화 키로 전송 함수 프리셋을 찾는다. 없으면 nullopt이다.
[[nodiscard]]
std::optional<TransferFunctionPreset> transferFunctionPresetFromKey(std::string_view key) noexcept;

/// @brief 프리셋을 LUT 행/배열 인덱스로 바꾼다.
[[nodiscard]]
constexpr std::uint32_t transferFunctionPresetIndex(TransferFunctionPreset preset) noexcept {
    return static_cast<std::uint32_t>(preset);
}

/**
 * @brief 전송 함수 모델을 검증한다.
 *
 * 범위·LUT 해상도·제어점 개수·위치/투명도 범위·순서·유한성을 검사하고 첫
 * 오류를 반환한다. 유효하면 `code == None`이다.
 */
[[nodiscard]]
TransferFunctionError validateTransferFunctionModel(const TransferFunctionModel& model) noexcept;

/**
 * @brief 스칼라 값을 모델 범위 기준 [0,1]로 정규화하고 클램프한다.
 *
 * 범위가 유효하지 않거나 값이 NaN·Inf이면 0을 돌려준다.
 */
[[nodiscard]]
float normalizeTransferFunctionValue(float value, const TransferFunctionRange& range) noexcept;

/// @brief 정규화 위치 t의 컬러맵 색을 계산한다. t는 [0,1]로 클램프된다.
[[nodiscard]]
std::array<float, 3> colormapTexel(ColormapPreset preset, float t) noexcept;

/// @brief 정규화 위치 t에서 제어점 목록을 선형 보간한 투명도를 계산한다.
[[nodiscard]]
float sampleTransferFunctionOpacity(const TransferFunctionModel& model, float t) noexcept;

/// @brief 프리셋 이름으로 전송 함수 모델을 만든다.
[[nodiscard]]
TransferFunctionModel transferFunctionPresetModel(TransferFunctionPreset preset);

/// @brief 프리셋에 해당하는 LUT를 결정적으로 생성한다.
[[nodiscard]]
TransferFunctionLutResult generateTransferFunctionLut(const TransferFunctionModel& model);

/**
 * @brief 지정한 LUT 해상도에서 일부 텍셀 범위만 결정적으로 생성한다 (6-C3).
 *
 * 프레임 예산 안에서 LUT 생성·업로드를 나눌 때 쓴다. 모델을 검증하고 범위를
 * 검사한 뒤 outRgba에 count * 4 float를 채운다.
 *
 * @param[in]  model      전송 함수 모델.
 * @param[in]  width      대상 LUT 텍셀 수. [min, max] 범위여야 한다.
 * @param[in]  firstIndex 시작 텍셀 인덱스.
 * @param[in]  count      생성할 텍셀 수.
 * @param[out] outRgba    count * 4개 이상의 float 배열.
 */
[[nodiscard]]
TransferFunctionError generateTransferFunctionLutRange(const TransferFunctionModel& model, std::uint32_t width,
                                                       std::uint32_t firstIndex, std::uint32_t count,
                                                       std::span<float> outRgba) noexcept;

/// @brief LUT float 배열의 FNV-1a 64 해시를 계산한다 (float 비트 little-endian).
[[nodiscard]]
std::uint64_t hashTransferFunctionLut(std::span<const float> texels) noexcept;

/// @brief 모델의 정규 직렬화 문자열을 만든다.
[[nodiscard]]
std::string serializeTransferFunctionModel(const TransferFunctionModel& model);

/// @brief 직렬화 문자열을 파싱하고 모델을 검증한다.
[[nodiscard]]
TransferFunctionParseResult parseTransferFunctionModel(std::string_view text);

/// @brief 모델 내용의 결정적 FNV-1a 64 해시이다. 검증 실패 모델은 0이다.
[[nodiscard]]
std::uint64_t hashTransferFunctionModel(const TransferFunctionModel& model) noexcept;

/// @brief 프리셋 모델의 결정적 해시이다.
[[nodiscard]]
std::uint64_t hashTransferFunctionPreset(TransferFunctionPreset preset) noexcept;

} // namespace nxt::renderer
