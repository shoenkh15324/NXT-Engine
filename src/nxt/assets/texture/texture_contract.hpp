#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace nxt::assets::texture {

// ---------------------------------------------------------------------------
// 지원 표
// ---------------------------------------------------------------------------

/// @brief 디코더가 받아들이는 이미지 파일 형식이다.
enum class TextureFileFormat : std::uint8_t {
    Png = 0,
    Jpeg,
    Count
};

/// @brief glTF가 이미지 바이트를 공급하는 위치이다.
enum class TextureStorage : std::uint8_t {
    ExternalFile = 0, ///< glTF 기준 상대 경로의 외부 파일
    DataUriBase64,    ///< 'data:' URI에 base64
    BufferView,       ///< bufferView 범위
    Count
};

/// @brief 디코딩 후 픽셀의 색 공간 해석이다.
enum class TextureColorSpace : std::uint8_t {
    Srgb = 0, ///< base color처럼 표시용 색 데이터
    Linear,   ///< 일반 수치 데이터
    Count
};

/// @brief 디코딩된 CPU 픽셀 형식이다. 2-B는 RGBA8만 만든다.
enum class TexturePixelFormat : std::uint8_t {
    Rgba8Srgb = 0,
    Rgba8Linear,
    Count
};

/// @brief UV 원점 규칙이다. glTF는 이미지의 왼쪽 위가 (0, 0)이다.
enum class TextureUvOrigin : std::uint8_t {
    TopLeft = 0,
    Count
};

/// @brief min/mag 필터의 의도이다. Vulkan 값 매핑은 2-B3이 맡는다.
enum class TextureFilter : std::uint8_t {
    Nearest = 0,
    Linear,
    NearestMipmapNearest,
    LinearMipmapNearest,
    NearestMipmapLinear,
    LinearMipmapLinear,
    Count
};

/// @brief UV wrap 모드이다.
enum class TextureWrap : std::uint8_t {
    Repeat = 0,
    ClampToEdge,
    MirroredRepeat,
    Count
};

/// @brief enum 값을 배열 인덱스로 바꾼다.
template <typename Enum>
[[nodiscard]]
constexpr std::size_t toIndex(Enum value) noexcept {
    return static_cast<std::size_t>(value);
}

/// @brief 2-B가 지원하는 형식·저장 위치·색 공간이다.
struct TextureSupport {
    std::array<bool, toIndex(TextureFileFormat::Count)> formats{};
    std::array<bool, toIndex(TextureStorage::Count)> storages{};
    std::array<bool, toIndex(TextureColorSpace::Count)> colorSpaces{};
};

/// @brief 2-B1이 실제로 지원하는 조합이다. 불변이므로 스레드 간 공유해도 된다.
inline constexpr TextureSupport kTextureSupport = [] {
    TextureSupport support{};

    support.formats[toIndex(TextureFileFormat::Png)] = true;
    support.formats[toIndex(TextureFileFormat::Jpeg)] = true;

    support.storages[toIndex(TextureStorage::ExternalFile)] = true;
    support.storages[toIndex(TextureStorage::DataUriBase64)] = true;
    support.storages[toIndex(TextureStorage::BufferView)] = true;

    support.colorSpaces[toIndex(TextureColorSpace::Srgb)] = true;
    support.colorSpaces[toIndex(TextureColorSpace::Linear)] = true;

    return support;
}();

[[nodiscard]]
constexpr bool isSupported(TextureFileFormat value) noexcept {
    return kTextureSupport.formats[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(TextureStorage value) noexcept {
    return kTextureSupport.storages[toIndex(value)];
}

[[nodiscard]]
constexpr bool isSupported(TextureColorSpace value) noexcept {
    return kTextureSupport.colorSpaces[toIndex(value)];
}

// ---------------------------------------------------------------------------
// 픽셀·UV·샘플러 계약
// ---------------------------------------------------------------------------

/// @brief 2-B는 항상 RGBA 4채널로 펼친다.
inline constexpr std::uint32_t kTextureChannels = 4u;

/// @brief base color 텍스처가 사용하는 TEXCOORD 세트이다.
inline constexpr std::uint32_t kBaseColorTexCoord = 0u;

/// @brief 이미지의 UV 원점이다.
inline constexpr TextureUvOrigin kTextureUvOrigin = TextureUvOrigin::TopLeft;

/// @brief 디코딩 시 세로 뒤집기를 하지 않는다.
inline constexpr bool kTextureFlipVertically = false;

/// @brief sampler가 없을 때 쓰는 "지정 없음" 값이다.
inline constexpr std::uint32_t kNoSamplerIndex = 0xFFFFFFFFu;

[[nodiscard]]
constexpr TexturePixelFormat pixelFormatFor(TextureColorSpace space) noexcept {
    return (space == TextureColorSpace::Linear) ? TexturePixelFormat::Rgba8Linear : TexturePixelFormat::Rgba8Srgb;
}

[[nodiscard]]
constexpr TextureColorSpace colorSpaceOf(TexturePixelFormat format) noexcept {
    return (format == TexturePixelFormat::Rgba8Linear) ? TextureColorSpace::Linear : TextureColorSpace::Srgb;
}

[[nodiscard]]
constexpr std::uint32_t channelCount(TexturePixelFormat) noexcept {
    return kTextureChannels;
}

/**
 * @brief 2-B3이 만들 sampler의 계약이다.
 *
 * glTF sampler가 없을 때의 기본값과 같다. clamp·nearest·anisotropy는
 * 2-B 범위 밖이므로 바꾸지 않는다.
 */
struct TextureSamplerContract {
    TextureFilter magFilter = TextureFilter::Linear;
    TextureFilter minFilter = TextureFilter::LinearMipmapLinear;
    TextureWrap wrapU = TextureWrap::Repeat;
    TextureWrap wrapV = TextureWrap::Repeat;
    bool anisotropy = false;
    bool compare = false;
};

/// @brief base color 텍스처의 기본 sampler 계약이다.
inline constexpr TextureSamplerContract kBaseColorSampler{};

// ---------------------------------------------------------------------------
// 입력 상한
// ---------------------------------------------------------------------------

/**
 * @brief 2-B1이 받아들이는 이미지 입력 상한이다.
 *
 * 상한 초과는 요청 전체를 실패시킨다. 값은 2-B4에서 비용을 측정한 뒤
 * 이 문서와 manifest를 같은 커밋에서 갱신해야 바꿀 수 있다.
 */
struct TextureLimits {
    /// @brief 이미지 파일 하나의 최대 바이트 수이다.
    std::uint64_t maxFileBytes = 16ull * 1024ull * 1024ull;

    /// @brief 가로·세로 각각의 최대 픽셀 수이다.
    std::uint32_t maxDimension = 2048u;

    /// @brief 전체 픽셀 수 상한이다.
    std::uint64_t maxPixels = 2048ull * 2048ull;

    /// @brief 디코딩된 RGBA8 바이트 상한이다.
    std::uint64_t maxDecodedBytes = 16ull * 1024ull * 1024ull;

    /// @brief glTF 하나가 참조할 수 있는 이미지 수 상한이다。
    std::uint32_t maxImagesPerDocument = 8u;
};

/// @brief 2-B1 이미지 입력 상한의 기본값이다.
inline constexpr TextureLimits kTextureLimits{};

// ---------------------------------------------------------------------------
// 오류 분류
// ---------------------------------------------------------------------------

/**
 * @brief 텍스처 요청이 보고할 수 있는 오류이다.
 *
 * 부분 성공은 없다. 어떤 값이든 텍스처 요청을 실패시킨다. 메시 요청과
 * 분리돼 있으며, 텍스처 실패는 기존 메시·씬을 바꾸지 않는다.
 */
enum class TextureError : std::uint8_t {
    None = 0,
    FileNotFound,               ///< 이미지 파일 또는 참조가 없다.
    FileUnreadable,             ///< 권한·IO 오류로 읽지 못했다.
    FileTooLarge,               ///< 파일 크기 상한을 넘었다.
    UnsupportedFormat,          ///< PNG/JPEG가 아니거나 선언 형식과 다르다.
    UnsupportedUriScheme,       ///< `data:` 이외의 URI 스킴이다.
    MalformedContainer,         ///< data URI base64 등 컨테이너가 잘못됐다.
    MalformedJson,              ///< 원본 glTF JSON이 잘못됐다.
    MissingRequiredField,       ///< 이미지 참조에 필요한 필드가 없다.
    UnsupportedExtension,       ///< 원본 glTF의 필수 확장을 지원하지 않는다.
    UnsupportedSceneFeature,    ///< 원본 glTF가 skins·animations를 쓴다.
    UnsupportedMaterialFeature, ///< baseColorTexture 외 재질 기능을 쓴다.
    NoTextureReference,         ///< 메시가 baseColorTexture를 참조하지 않는다.
    MissingImageSource,         ///< 이미지에 uri도 bufferView도 없다.
    ImageOutOfRange,            ///< 이미지 bufferView 범위를 읽을 수 없다.
    UnsupportedMimeType,        ///< mimeType이 PNG/JPEG가 아니다.
    MalformedImage,             ///< 디코더가 파일 내용을 해석하지 못했다.
    SizeLimitExceeded,          ///< 크기·픽셀·디코딩 바이트 상한을 넘었다.
    Count
};

/// @brief 오류를 보고·집계할 때 쓰는 상위 범주이다.
enum class TextureErrorCategory : std::uint8_t {
    None = 0,
    Io,
    Container,
    Schema,
    Unsupported,
    Reference,
    Data,
    Budget,
    Image,
    Count
};

/// @brief 오류의 상위 범주를 반환한다.
[[nodiscard]]
constexpr TextureErrorCategory categoryOf(TextureError error) noexcept {
    switch (error) {
        case TextureError::None:
            return TextureErrorCategory::None;

        case TextureError::FileNotFound:
        case TextureError::FileUnreadable:
            return TextureErrorCategory::Io;

        case TextureError::MalformedContainer:
            return TextureErrorCategory::Container;

        case TextureError::MalformedJson:
        case TextureError::MissingRequiredField:
            return TextureErrorCategory::Schema;

        case TextureError::UnsupportedFormat:
        case TextureError::UnsupportedUriScheme:
        case TextureError::UnsupportedExtension:
        case TextureError::UnsupportedSceneFeature:
        case TextureError::UnsupportedMaterialFeature:
        case TextureError::UnsupportedMimeType:
            return TextureErrorCategory::Unsupported;

        case TextureError::NoTextureReference:
        case TextureError::MissingImageSource:
            return TextureErrorCategory::Reference;

        case TextureError::ImageOutOfRange:
            return TextureErrorCategory::Data;

        case TextureError::FileTooLarge:
        case TextureError::SizeLimitExceeded:
            return TextureErrorCategory::Budget;

        case TextureError::MalformedImage:
            return TextureErrorCategory::Image;

        case TextureError::Count:
            break;
    }

    return TextureErrorCategory::None;
}

/// @brief 오류를 로그·fixture manifest에 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(TextureError error) noexcept {
    switch (error) {
        case TextureError::None:
            return "none";
        case TextureError::FileNotFound:
            return "file_not_found";
        case TextureError::FileUnreadable:
            return "file_unreadable";
        case TextureError::FileTooLarge:
            return "file_too_large";
        case TextureError::UnsupportedFormat:
            return "unsupported_format";
        case TextureError::UnsupportedUriScheme:
            return "unsupported_uri_scheme";
        case TextureError::MalformedContainer:
            return "malformed_container";
        case TextureError::MalformedJson:
            return "malformed_json";
        case TextureError::MissingRequiredField:
            return "missing_required_field";
        case TextureError::UnsupportedExtension:
            return "unsupported_extension";
        case TextureError::UnsupportedSceneFeature:
            return "unsupported_scene_feature";
        case TextureError::UnsupportedMaterialFeature:
            return "unsupported_material_feature";
        case TextureError::NoTextureReference:
            return "no_texture_reference";
        case TextureError::MissingImageSource:
            return "missing_image_source";
        case TextureError::ImageOutOfRange:
            return "image_out_of_range";
        case TextureError::UnsupportedMimeType:
            return "unsupported_mime_type";
        case TextureError::MalformedImage:
            return "malformed_image";
        case TextureError::SizeLimitExceeded:
            return "size_limit_exceeded";
        case TextureError::Count:
            break;
    }

    return "unknown";
}

/// @brief 오류 범주를 로그에 쓰는 짧은 문자열로 바꾼다.
[[nodiscard]]
constexpr std::string_view toString(TextureErrorCategory category) noexcept {
    switch (category) {
        case TextureErrorCategory::None:
            return "none";
        case TextureErrorCategory::Io:
            return "io";
        case TextureErrorCategory::Container:
            return "container";
        case TextureErrorCategory::Schema:
            return "schema";
        case TextureErrorCategory::Unsupported:
            return "unsupported";
        case TextureErrorCategory::Reference:
            return "reference";
        case TextureErrorCategory::Data:
            return "data";
        case TextureErrorCategory::Budget:
            return "budget";
        case TextureErrorCategory::Image:
            return "image";
        case TextureErrorCategory::Count:
            break;
    }

    return "unknown";
}

} // namespace nxt::assets::texture
