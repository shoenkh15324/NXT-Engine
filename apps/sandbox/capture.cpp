#include "capture.hpp"

#include <cstddef>
#include <format>
#include <fstream>
#include <nxt/graphics/rhi/common/enums.hpp>

namespace nxt::sandbox {

namespace {

/// @brief FNV-1a 64 오프셋 베이시스이다.
constexpr std::uint64_t kFnvOffsetBasis = 1469598103934665603ull;

/// @brief FNV-1a 64 소수이다.
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

/// @brief 해시에 바이트 하나를 섞는다.
void mixByte(std::uint64_t& hash, unsigned char value) noexcept {
    hash = (hash ^ value) * kFnvPrime;
}

/// @brief 해시에 64비트 워드를 리틀 엔디언 순서로 섞는다.
void mixWord(std::uint64_t& hash, std::uint64_t value) noexcept {
    for (int shift = 0; shift < 64; shift += 8) {
        mixByte(hash, static_cast<unsigned char>((value >> shift) & 0xFFu));
    }
}

} // namespace

std::uint64_t hashCapturedFrame(const engine::CapturedFrame& frame) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    mixWord(hash, frame.extent.width);
    mixWord(hash, frame.extent.height);
    mixWord(hash, static_cast<std::uint64_t>(frame.format));
    for (const std::byte pixel : frame.pixels) {
        mixByte(hash, static_cast<unsigned char>(pixel));
    }
    return hash;
}

std::uint64_t hashFiles(std::span<const std::filesystem::path> files) {
    std::uint64_t hash = kFnvOffsetBasis;
    for (const std::filesystem::path& file : files) {
        const std::string label = file.string();
        for (const char ch : label) {
            mixByte(hash, static_cast<unsigned char>(ch));
        }

        std::ifstream input(file, std::ios::binary);
        if (!input) {
            continue;
        }
        unsigned char buffer[8192];
        while (input) {
            input.read(reinterpret_cast<char*>(buffer), sizeof(buffer));
            const std::streamsize read = input.gcount();
            for (std::streamsize index = 0; index < read; ++index) {
                mixByte(hash, buffer[index]);
            }
        }
    }
    return hash;
}

bool writeCapturedFramePpm(const engine::CapturedFrame& frame, const std::filesystem::path& path) {
    using graphics::rhi::Format;
    const bool isBgra = (frame.format == Format::B8G8R8A8Srgb) || (frame.format == Format::B8G8R8A8Unorm);
    const std::size_t pixelCount = static_cast<std::size_t>(frame.extent.width) * frame.extent.height;
    if (frame.pixels.size() != pixelCount * 4u) {
        return false;
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << "P6\n" << frame.extent.width << ' ' << frame.extent.height << "\n255\n";
    for (std::size_t index = 0; index < pixelCount; ++index) {
        const std::byte* pixel = frame.pixels.data() + index * 4u;
        const std::byte red = isBgra ? pixel[2] : pixel[0];
        const std::byte green = pixel[1];
        const std::byte blue = isBgra ? pixel[0] : pixel[2];
        output.write(reinterpret_cast<const char*>(&red), 1);
        output.write(reinterpret_cast<const char*>(&green), 1);
        output.write(reinterpret_cast<const char*>(&blue), 1);
    }
    return output.good();
}

bool writeCaptureInfoJson(const std::filesystem::path& path, const engine::RenderFeatures& features,
                          std::uint64_t fixtureHash, const engine::CapturedFrame& frame) {
    const std::string text = std::format(
        "{{\"features\":\"{}\",\"fixtureHash\":\"{:016x}\",\"frameHash\":\"{:016x}\",\"width\":{},\"height\":{},"
        "\"format\":{}}}\n",
        engine::describeRenderFeatures(features), fixtureHash, hashCapturedFrame(frame), frame.extent.width,
        frame.extent.height, static_cast<std::uint32_t>(frame.format));

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << text;
    return output.good();
}

} // namespace nxt::sandbox
