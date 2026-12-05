#include "shader_loader.hpp"

#include <fstream>
#include <nxt/core/diagnostics/log.hpp>

namespace nxt::sandbox {

std::vector<std::uint32_t> loadSpirv(const std::filesystem::path& path) {
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file) {
        NXT_LOG_ERROR(Renderer, Passes, "shader open failed: {}", path.string());
        return {};
    }

    const std::streamsize byteSize = file.tellg();
    if ((byteSize <= 0) || ((byteSize % static_cast<std::streamsize>(sizeof(std::uint32_t))) != 0)) {
        NXT_LOG_ERROR(Renderer, Passes, "shader size is not a multiple of 4: {}", path.string());
        return {};
    }

    std::vector<std::uint32_t> words(static_cast<std::size_t>(byteSize) / sizeof(std::uint32_t));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(words.data()), byteSize);
    if (!file) {
        NXT_LOG_ERROR(Renderer, Passes, "shader read failed: {}", path.string());
        return {};
    }

    NXT_LOG_INFO(Renderer, Passes, "shader loaded: {} ({} words)", path.filename().string(), words.size());
    return words;
}

} // namespace nxt::sandbox
