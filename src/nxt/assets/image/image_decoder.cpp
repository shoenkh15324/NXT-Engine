#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <nxt/assets/image/image_decoder.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <stb_image.h>
#include <string>
#include <utility>

namespace nxt::assets::texture {

namespace {

DecodeResult fail(TextureError error, std::string detail) {
    DecodeResult result;
    result.error = error;
    result.detail = std::move(detail);
    return result;
}

bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if ((a != 0) && (b > (std::numeric_limits<std::uint64_t>::max)() / a)) {
        return false;
    }
    out = a * b;
    return true;
}

TextureError mapReadError(platform::filesystem::FileReadError error, std::string& detail) {
    switch (error) {
        case platform::filesystem::FileReadError::None:
            return TextureError::None;
        case platform::filesystem::FileReadError::NotFound:
            detail = "image file was not found";
            return TextureError::FileNotFound;
        case platform::filesystem::FileReadError::Unreadable:
            detail = "image file could not be read";
            return TextureError::FileUnreadable;
        case platform::filesystem::FileReadError::TooLarge:
            detail = "image file exceeds the size limit";
            return TextureError::FileTooLarge;
    }

    detail = "image file read failed";
    return TextureError::FileUnreadable;
}

std::string_view failureReason() noexcept {
    const char* reason = stbi_failure_reason();
    return (reason != nullptr) ? std::string_view{reason} : std::string_view{};
}

} // namespace

std::optional<TextureFileFormat> formatFromMime(std::string_view mimeType) noexcept {
    if (mimeType == "image/png") {
        return TextureFileFormat::Png;
    }
    if ((mimeType == "image/jpeg") || (mimeType == "image/jpg")) {
        return TextureFileFormat::Jpeg;
    }
    return std::nullopt;
}

std::optional<TextureFileFormat> formatFromPath(std::string_view path) noexcept {
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos) {
        return std::nullopt;
    }

    const std::string_view extension = path.substr(dot);
    if ((extension == ".png") || (extension == ".PNG")) {
        return TextureFileFormat::Png;
    }
    if ((extension == ".jpg") || (extension == ".jpeg") || (extension == ".JPG") || (extension == ".JPEG")) {
        return TextureFileFormat::Jpeg;
    }
    return std::nullopt;
}

std::string_view mimeTypeOf(TextureFileFormat format) noexcept {
    switch (format) {
        case TextureFileFormat::Png:
            return "image/png";
        case TextureFileFormat::Jpeg:
            return "image/jpeg";
        case TextureFileFormat::Count:
            break;
    }
    return {};
}

TextureFileFormat detectFormat(std::span<const std::byte> bytes) noexcept {
    if (bytes.size() >= 8) {
        const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
        static constexpr unsigned char kPngSignature[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
        if (std::equal(std::begin(kPngSignature), std::end(kPngSignature), data)) {
            return TextureFileFormat::Png;
        }
    }

    if (bytes.size() >= 3) {
        const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
        if ((data[0] == 0xFF) && (data[1] == 0xD8) && (data[2] == 0xFF)) {
            return TextureFileFormat::Jpeg;
        }
    }

    return TextureFileFormat::Count;
}

DecodeResult decodeImage(std::span<const std::byte> bytes, std::optional<TextureFileFormat> declaredFormat,
                         TextureColorSpace colorSpace, const TextureLimits& limits) {
    if (bytes.empty()) {
        return fail(TextureError::MalformedImage, "image is empty");
    }
    if (bytes.size() > limits.maxFileBytes) {
        return fail(TextureError::FileTooLarge, "image file exceeds the size limit");
    }

    const TextureFileFormat format = detectFormat(bytes);
    if (format == TextureFileFormat::Count) {
        return fail(TextureError::UnsupportedFormat, "image is not PNG or JPEG");
    }
    if (declaredFormat.has_value() && (*declaredFormat != format)) {
        return fail(TextureError::UnsupportedFormat, "declared image format does not match the content");
    }

    int width = 0;
    int height = 0;
    int components = 0;
    const auto* data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int size = static_cast<int>(bytes.size());

    if (!stbi_info_from_memory(data, size, &width, &height, &components)) {
        const std::string detail{failureReason()};
        return fail(TextureError::MalformedImage, detail.empty() ? "image header could not be parsed" : detail);
    }
    if ((width <= 0) || (height <= 0)) {
        return fail(TextureError::MalformedImage, "image dimensions are invalid");
    }
    if ((static_cast<std::uint64_t>(width) > limits.maxDimension) ||
        (static_cast<std::uint64_t>(height) > limits.maxDimension)) {
        return fail(TextureError::SizeLimitExceeded, "image dimension exceeds the limit");
    }

    std::uint64_t pixels = 0;
    if (!checkedMul(static_cast<std::uint64_t>(width), static_cast<std::uint64_t>(height), pixels) ||
        (pixels > limits.maxPixels)) {
        return fail(TextureError::SizeLimitExceeded, "image pixel count exceeds the limit");
    }

    std::uint64_t decodedBytes = 0;
    if (!checkedMul(pixels, static_cast<std::uint64_t>(kTextureChannels), decodedBytes) ||
        (decodedBytes > limits.maxDecodedBytes)) {
        return fail(TextureError::SizeLimitExceeded, "decoded image size exceeds the limit");
    }

    core::time::Timer timer;
    int decodedWidth = 0;
    int decodedHeight = 0;
    int decodedComponents = 0;
    stbi_uc* decoded = stbi_load_from_memory(data, size, &decodedWidth, &decodedHeight, &decodedComponents,
                                             static_cast<int>(kTextureChannels));
    const std::uint64_t decodeNs = timer.elapsedNs();
    if (decoded == nullptr) {
        const std::string detail{failureReason()};
        return fail(TextureError::MalformedImage, detail.empty() ? "image could not be decoded" : detail);
    }
    if ((decodedWidth != width) || (decodedHeight != height)) {
        stbi_image_free(decoded);
        return fail(TextureError::MalformedImage, "decoded image dimensions changed");
    }

    CpuImage image;
    image.width = static_cast<std::uint32_t>(decodedWidth);
    image.height = static_cast<std::uint32_t>(decodedHeight);
    image.format = pixelFormatFor(colorSpace);
    image.pixels.assign(reinterpret_cast<const std::byte*>(decoded),
                        reinterpret_cast<const std::byte*>(decoded) + static_cast<std::size_t>(decodedBytes));
    stbi_image_free(decoded);

    DecodeResult result;
    result.image = std::move(image);
    result.decodeNs = decodeNs;
    return result;
}

DecodeResult decodeImageFile(const std::filesystem::path& contentRoot, std::string_view relativePath,
                             TextureColorSpace colorSpace, const TextureLimits& limits) {
    const std::optional<TextureFileFormat> declaredFormat = formatFromPath(relativePath);
    if (!declaredFormat.has_value()) {
        return fail(TextureError::UnsupportedFormat, "only .png, .jpg, and .jpeg images are supported");
    }

    const std::optional<std::filesystem::path> resolved =
        platform::filesystem::resolveContainedPath(contentRoot, relativePath);
    if (!resolved.has_value()) {
        return fail(TextureError::FileNotFound, "image path is outside the content root or is not safe");
    }

    core::time::Timer readTimer;
    platform::filesystem::FileReadResult file = platform::filesystem::readFile(*resolved, limits.maxFileBytes);
    const std::uint64_t readNs = readTimer.elapsedNs();

    if (!file.ok()) {
        std::string detail;
        const TextureError error = mapReadError(file.error, detail);
        DecodeResult result = fail(error, std::move(detail));
        result.readNs = readNs;
        return result;
    }

    DecodeResult result = decodeImage(std::span<const std::byte>{file.bytes.data(), file.bytes.size()}, declaredFormat,
                                      colorSpace, limits);
    result.readNs = readNs;
    return result;
}

} // namespace nxt::assets::texture
