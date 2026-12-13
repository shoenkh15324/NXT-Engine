#pragma once

#include <cstdint>
#include <filesystem>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/frame_loop.hpp>
#include <span>

namespace nxt::sandbox {

/**
 * @brief 캡처 프레임의 FNV-1a 64 해시이다 (3-D0-2).
 *
 * 크기·픽셀 형식·픽셀 바이트를 순서대로 섞는다. 같은 설정의 두 실행이 같은
 * 해시를 내면 화면이 같다고 판정한다.
 *
 * @param[in] frame 캡처 프레임.
 * @return 숫자 해시이다.
 */
[[nodiscard]]
std::uint64_t hashCapturedFrame(const engine::CapturedFrame& frame) noexcept;

/**
 * @brief 파일 바이트들의 FNV-1a 해시이다 (3-D0-2 fixture 해시).
 *
 * 없는 파일은 경로 문자열만 섞는다. 존재 여부는 해시에 반영되지 않으므로,
 * 누락 파일은 로딩 실패로 드러난다.
 *
 * @param[in] files 읽을 파일 목록.
 * @return 해시이다.
 */
[[nodiscard]]
std::uint64_t hashFiles(std::span<const std::filesystem::path> files);

/**
 * @brief 캡처를 PPM(P6)으로 쓴다 (3-D0-2).
 *
 * @param[in] frame 캡처 프레임.
 * @param[in] path  출력 경로.
 * @return 쓰기에 성공하면 true.
 */
[[nodiscard]]
bool writeCapturedFramePpm(const engine::CapturedFrame& frame, const std::filesystem::path& path);

/**
 * @brief 캡처 정보를 JSON으로 쓴다 (3-D0-2).
 *
 * @param[in] path        출력 경로.
 * @param[in] features    적용된 측정 스위치.
 * @param[in] fixtureHash 콘텐츠 해시.
 * @param[in] frame       캡처 프레임. 해시는 여기서 계산해 넣는다.
 * @return 쓰기에 성공하면 true.
 */
[[nodiscard]]
bool writeCaptureInfoJson(const std::filesystem::path& path, const engine::RenderFeatures& features,
                          std::uint64_t fixtureHash, const engine::CapturedFrame& frame);

} // namespace nxt::sandbox
