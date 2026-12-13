#pragma once

#include "options.hpp"

#include <cstddef>
#include <filesystem>
#include <nxt/engine/engine.hpp>
#include <nxt/renderer/camera/camera.hpp>
#include <string>

namespace nxt::sandbox {

/**
 * @brief 벤치마크 결과가 실패로 판정되는지 반환한다 (3-D2).
 *
 * 창이 닫혔거나 자산 로딩·업로드 실패가 하나라도 있으면 true이다. 종료 코드와
 * JSON `status`가 이 판정을 공유한다.
 *
 * @param[in] result 벤치마크 결과.
 * @return 실패면 true.
 */
[[nodiscard]]
bool benchmarkFailed(const engine::BenchmarkResult& result) noexcept;

/**
 * @brief 벤치마크 전체 결과를 JSON으로 쓴다 (3-D2).
 *
 * @param[in] path           출력 경로.
 * @param[in] options        적용된 옵션.
 * @param[in] result         벤치마크 결과.
 * @param[in] fixtureHash    콘텐츠 해시 (3-D1).
 * @param[in] frameHash      캡처 해시. 캡처가 없으면 비어 있다.
 * @param[in] actualWorkers  실제로 만든 worker 수.
 * @param[in] meshCount      벤치마크 헤더와 같은 메시 수 정의.
 * @param[in] camera         적용된 카메라 (엔진 카메라의 현재 값).
 * @return 쓰기에 성공하면 true.
 */
[[nodiscard]]
bool writeBenchmarkReportJson(const std::filesystem::path& path, const Options& options,
                              const engine::BenchmarkResult& result, std::uint64_t fixtureHash,
                              const std::string& frameHash, std::size_t actualWorkers, std::size_t meshCount,
                              const renderer::Camera& camera);

} // namespace nxt::sandbox
