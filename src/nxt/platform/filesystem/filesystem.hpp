#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace nxt::platform::filesystem {

/// @brief 파일 읽기 실패 원인이다.
enum class FileReadError : std::uint8_t {
    None = 0,
    NotFound,
    Unreadable,
    TooLarge,
};

/// @brief 파일 바이트와 읽기 결과이다.
struct FileReadResult {
    std::vector<std::byte> bytes;
    FileReadError error = FileReadError::None;

    [[nodiscard]]
    bool ok() const noexcept {
        return error == FileReadError::None;
    }
};

/// @brief 절대 경로, `..`, 드라이브 문자, 역슬래시를 거부한다.
[[nodiscard]]
bool isSafeRelativePath(std::string_view path) noexcept;

/**
 * @brief root 아래의 안전한 상대 경로를 정규화해 반환한다.
 *
 * root 밖으로 나가거나 정규화에 실패하면 nullopt를 반환한다.
 */
[[nodiscard]]
std::optional<std::filesystem::path> resolveContainedPath(const std::filesystem::path& root, std::string_view relative);

/// @brief 파일을 최대 maxBytes까지 읽는다.
[[nodiscard]]
FileReadResult readFile(const std::filesystem::path& path, std::uint64_t maxBytes);

} // namespace nxt::platform::filesystem
