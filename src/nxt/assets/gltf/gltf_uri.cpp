#include <algorithm>
#include <array>
#include <cgltf.h>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/gltf/gltf_loader_internal.hpp>
#include <nxt/assets/image/image_decoder.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace nxt::assets::gltf {

bool checkedAdd(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if (a > std::numeric_limits<std::uint64_t>::max() - b) {
        return false;
    }
    out = a + b;
    return true;
}

bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if ((a != 0) && (b > std::numeric_limits<std::uint64_t>::max() / a)) {
        return false;
    }
    out = a * b;
    return true;
}

std::uint32_t readLe32(const std::byte* bytes) noexcept {
    return static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[0])) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[1])) << 8) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[2])) << 16) |
           (static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(bytes[3])) << 24);
}

std::string_view viewOf(const char* text) noexcept {
    return text != nullptr ? std::string_view{text} : std::string_view{};
}

std::string lowerAscii(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char c : text) {
        if ((c >= 'A') && (c <= 'Z')) {
            result.push_back(static_cast<char>(c - 'A' + 'a'));
        } else {
            result.push_back(c);
        }
    }
    return result;
}

bool isDataUri(std::string_view uri) noexcept {
    return uri.starts_with("data:");
}

bool hasUriSchema(std::string_view uri) noexcept {
    const std::size_t colon = uri.find(':');
    if ((colon == std::string_view::npos) || (colon == 0)) {
        return false;
    }

    for (std::size_t i = 0; i < colon; ++i) {
        const char c = uri[i];
        const bool alpha = ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z'));
        if (i == 0) {
            if (!alpha) {
                return false;
            }
            continue;
        }

        if (!alpha && !((c >= '0') && (c <= '9')) && (c != '+') && (c != '-') && (c != '.')) {
            return false;
        }
    }

    return true;
}

int hexValue(char c) noexcept {
    if ((c >= '0') && (c <= '9')) {
        return c - '0';
    }
    if ((c >= 'a') && (c <= 'f')) {
        return c - 'a' + 10;
    }
    if ((c >= 'A') && (c <= 'F')) {
        return c - 'A' + 10;
    }
    return -1;
}

std::optional<std::string> percentDecode(std::string_view text) {
    std::string result;
    result.reserve(text.size());

    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            if (text[i] == '\0') {
                return std::nullopt;
            }
            result.push_back(text[i]);
            continue;
        }

        if ((i + 2) >= text.size()) {
            return std::nullopt;
        }

        const int high = hexValue(text[i + 1]);
        const int low = hexValue(text[i + 2]);
        if ((high < 0) || (low < 0)) {
            return std::nullopt;
        }

        const char decoded = static_cast<char>((high << 4) | low);
        if (decoded == '\0') {
            return std::nullopt;
        }

        result.push_back(decoded);
        i += 2;
    }

    return result;
}

int base64Value(char c) noexcept {
    if ((c >= 'A') && (c <= 'Z')) {
        return c - 'A';
    }
    if ((c >= 'a') && (c <= 'z')) {
        return c - 'a' + 26;
    }
    if ((c >= '0') && (c <= '9')) {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

bool decodeBase64(std::string_view text, std::vector<std::byte>& out) {
    out.clear();

    if (text.empty()) {
        return true;
    }

    if ((text.size() % 4) != 0) {
        return false;
    }

    std::size_t padding = 0;
    if (text.back() == '=') {
        ++padding;
    }
    if ((text.size() >= 2) && (text[text.size() - 2] == '=')) {
        ++padding;
    }
    if (padding > 2) {
        return false;
    }

    out.reserve((text.size() / 4) * 3 - padding);

    std::uint32_t buffer = 0;
    int bits = 0;

    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '=') {
            if (i < (text.size() - padding)) {
                return false;
            }
            continue;
        }

        const int value = base64Value(c);
        if (value < 0) {
            return false;
        }

        buffer = (buffer << 6) | static_cast<std::uint32_t>(value);
        bits += 6;

        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::byte>((buffer >> bits) & 0xFFu));
        }
    }

    return true;
}

GltfError decodeDataUri(std::string_view uri, std::vector<std::byte>& out, std::string* mediaType,
                        std::string& detail) {
    const std::size_t comma = uri.find(',');
    if (comma == std::string_view::npos) {
        detail = "data URI has no comma";
        return GltfError::MalformedContainer;
    }

    const std::string_view metadata = uri.substr(5, comma - 5);
    if (!metadata.ends_with(";base64")) {
        detail = "data URI is not base64";
        return GltfError::UnsupportedUriScheme;
    }

    if (mediaType != nullptr) {
        *mediaType = std::string{metadata.substr(0, metadata.size() - 7)};
    }

    if (!decodeBase64(uri.substr(comma + 1), out)) {
        detail = "data URI base64 is invalid";
        return GltfError::MalformedContainer;
    }

    return GltfError::None;
}

} // namespace nxt::assets::gltf
