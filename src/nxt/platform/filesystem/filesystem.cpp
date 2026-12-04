#include <fstream>
#include <limits>
#include <nxt/platform/filesystem/filesystem.hpp>
#include <system_error>

namespace nxt::platform::filesystem {

bool isSafeRelativePath(std::string_view path) noexcept {
    if (path.empty()) {
        return false;
    }

    if (path.front() == '/') {
        return false;
    }

    if (path.find('\\') != std::string_view::npos) {
        return false;
    }

    // Windows 드라이브 문자와 URI 스킴을 함께 거부한다.
    if (path.find(':') != std::string_view::npos) {
        return false;
    }

    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = path.find('/', start);
        const std::string_view part =
            path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);

        if (part.empty() || part == "..") {
            return false;
        }

        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }

    return true;
}

std::optional<std::filesystem::path> resolveContainedPath(const std::filesystem::path& root,
                                                          std::string_view relative) {
    if (!isSafeRelativePath(relative)) {
        return std::nullopt;
    }

    std::error_code error;
    const std::filesystem::path rootCanonical = std::filesystem::weakly_canonical(root, error);
    if (error) {
        return std::nullopt;
    }

    const std::filesystem::path candidate =
        std::filesystem::weakly_canonical(rootCanonical / std::filesystem::path{std::string{relative}}, error);
    if (error) {
        return std::nullopt;
    }

    const std::filesystem::path relativeToRoot = candidate.lexically_relative(rootCanonical);
    if (relativeToRoot.empty()) {
        return std::nullopt;
    }

    for (const auto& part : relativeToRoot) {
        if (part == "..") {
            return std::nullopt;
        }
    }

    return candidate;
}

FileReadResult readFile(const std::filesystem::path& path, std::uint64_t maxBytes) {
    FileReadResult result;

    std::error_code error;
    const std::filesystem::file_status status = std::filesystem::status(path, error);
    if (error) {
        result.error =
            (error == std::errc::no_such_file_or_directory) ? FileReadError::NotFound : FileReadError::Unreadable;
        return result;
    }

    if (!std::filesystem::exists(status)) {
        result.error = FileReadError::NotFound;
        return result;
    }

    if (!std::filesystem::is_regular_file(status)) {
        result.error = FileReadError::Unreadable;
        return result;
    }

    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error) {
        result.error = FileReadError::Unreadable;
        return result;
    }

    if (size > maxBytes || size > static_cast<std::uintmax_t>(std::numeric_limits<std::size_t>::max()) ||
        size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
        result.error = FileReadError::TooLarge;
        return result;
    }

    std::ifstream stream{path, std::ios::binary};
    if (!stream.is_open()) {
        result.error = FileReadError::Unreadable;
        return result;
    }

    result.bytes.resize(static_cast<std::size_t>(size));
    if (size > 0) {
        stream.read(reinterpret_cast<char*>(result.bytes.data()), static_cast<std::streamsize>(size));
        if (!stream || stream.gcount() != static_cast<std::streamsize>(size)) {
            result.bytes.clear();
            result.error = FileReadError::Unreadable;
        }
    }

    return result;
}

} // namespace nxt::platform::filesystem
