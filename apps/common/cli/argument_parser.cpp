#include "cli/argument_parser.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace nxt::app::cli {

bool parsePositiveCount(std::string_view text, const char* option, std::uint32_t& value) {
    std::uint32_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid = text.empty() || (text.front() == '-') || (error != std::errc{}) ||
                         (end != text.data() + text.size()) || (parsed == 0);
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

bool parseNonNegativeCount(std::string_view text, const char* option, std::uint32_t& value) {
    std::uint32_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid =
        text.empty() || (text.front() == '-') || (error != std::errc{}) || (end != text.data() + text.size());
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

bool parseUnsigned64(std::string_view text, const char* option, std::uint64_t& value) {
    std::uint64_t parsed = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid =
        text.empty() || (text.front() == '-') || (error != std::errc{}) || (end != text.data() + text.size());
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

bool parseOnOff(std::string_view text, const char* option, bool& value) {
    if (text == "on") {
        value = true;
        return true;
    }
    if (text == "off") {
        value = false;
        return true;
    }

    std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
    return false;
}

bool parseFloat(std::string_view text, const char* option, float& value) {
    float parsed = 0.0f;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid = (error != std::errc{}) || (end != text.data() + text.size()) || !std::isfinite(parsed);
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

bool parsePositiveFloat(std::string_view text, const char* option, float& value) {
    float parsed = 0.0f;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);

    const bool invalid =
        (error != std::errc{}) || (end != text.data() + text.size()) || !std::isfinite(parsed) || !(parsed > 0.0f);
    if (invalid) {
        std::fprintf(stderr, "invalid %s: %.*s\n", option, static_cast<int>(text.size()), text.data());
        return false;
    }

    value = parsed;
    return true;
}

} // namespace nxt::app::cli
