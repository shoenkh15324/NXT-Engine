#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace nxt::sandbox {

/**
 * @brief SPIR-V 파일을 32비트 워드 배열로 읽는다.
 *
 * createShader()는 std::span<const std::uint32_t>를 받으므로 바이트 배열이 아니라 워드
 * 단위로 읽는다. 파일 크기가 4의 배수가 아니면 SPIR-V가 아니므로 실패로 본다.
 *
 * @param[in] path 읽을 .spv 파일 경로.
 * @return 읽은 워드 배열. 실패하면 비어 있다.
 */
[[nodiscard]]
std::vector<std::uint32_t> loadSpirv(const std::filesystem::path& path);

} // namespace nxt::sandbox
