#pragma once

#include <cstdint>
#include <filesystem>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/cpu_image.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace nxt::assets::texture {

/// @brief 한 번의 디코딩 결과이다.
struct DecodeResult {
    TextureError error = TextureError::None;
    std::string detail;
    CpuImage image;

    /// @brief 파일 읽기 시간이다. 내장 바이트 디코딩에서는 0이다.
    std::uint64_t readNs = 0;

    /// @brief 헤더 검사와 픽셀 디코딩을 포함한 시간이다.
    std::uint64_t decodeNs = 0;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == TextureError::None;
    }
};

/// @brief `image/png`, `image/jpeg` 같은 MIME을 지원 형식으로 바꾼다.
[[nodiscard]]
std::optional<TextureFileFormat> formatFromMime(std::string_view mimeType) noexcept;

/// @brief `.png`, `.jpg`, `.jpeg` 확장자를 지원 형식으로 바꾼다.
[[nodiscard]]
std::optional<TextureFileFormat> formatFromPath(std::string_view path) noexcept;

/// @brief 파일 형식의 MIME 문자열을 반환한다. `Count`면 빈 view다.
[[nodiscard]]
std::string_view mimeTypeOf(TextureFileFormat format) noexcept;

/// @brief 시그니처로 파일 형식을 판별한다. PNG/JPEG가 아니면 `Count`이다.
[[nodiscard]]
TextureFileFormat detectFormat(std::span<const std::byte> bytes) noexcept;

/**
 * @brief 메모리의 이미지 바이트를 RGBA8로 디코딩한다.
 *
 * @param[in] bytes          이미지 파일 바이트.
 * @param[in] declaredFormat MIME·확장자가 선언한 형식. 비어 있으면 시그니처를 따른다.
 * @param[in] colorSpace     sRGB(색 데이터) 또는 Linear(수치 데이터).
 */
[[nodiscard]]
DecodeResult decodeImage(std::span<const std::byte> bytes, std::optional<TextureFileFormat> declaredFormat,
                         TextureColorSpace colorSpace, const TextureLimits& limits = kTextureLimits);

/**
 * @brief 파일을 읽고 RGBA8로 디코딩한다.
 *
 * 경로는 `contentRoot` 기준 상대 경로이며, 확장자와 실제 시그니처가 모두
 * PNG/JPEG여야 한다.
 */
[[nodiscard]]
DecodeResult decodeImageFile(const std::filesystem::path& contentRoot, std::string_view relativePath,
                             TextureColorSpace colorSpace, const TextureLimits& limits = kTextureLimits);

} // namespace nxt::assets::texture
