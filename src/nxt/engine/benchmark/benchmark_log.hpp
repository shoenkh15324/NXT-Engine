#pragma once

#include <nxt/renderer/renderer_stats.hpp>
#include <string>

namespace nxt::engine {

struct BenchmarkResult;
struct FrameSummary;

/**
 * @brief 벤치마크 결과 요약을 key=value 한 줄로 만든다.
 */
[[nodiscard]]
std::string formatBenchmarkResultLine(const BenchmarkResult& result,
                                      const ::nxt::renderer::RendererGraphStats& graphStats, bool profilerEnabled,
                                      double objectsPerSecond);

/**
 * @brief 벤치마크 타이밍 지표를 key=value 한 줄로 만든다.
 */
[[nodiscard]]
std::string formatBenchmarkTimingLine(const FrameSummary& summary,
                                      const ::nxt::renderer::RendererGraphStats& graphStats);

/**
 * @brief 애셋 로딩·업로드 누적 통계를 key=value 한 줄로 만든다.
 */
[[nodiscard]]
std::string formatBenchmarkAssetsLine(const BenchmarkResult& result);

/**
 * @brief 마지막 데이터셋 상태·진행률·바이트·오류를 key=value 한 줄로 만든다 (6-C2).
 */
[[nodiscard]]
std::string formatBenchmarkDatasetLine(const BenchmarkResult& result);

/**
 * @brief 데이터셋 요청·로딩·업로드 단계별 시간을 key=value 한 줄로 만든다 (6-C4).
 */
[[nodiscard]]
std::string formatBenchmarkDatasetTimingLine(const BenchmarkResult& result);

/**
 * @brief 중립 데이터·시각화 파라미터의 직렬화 키와 값을 key=value 한 줄로 만든다 (6-C5).
 */
[[nodiscard]]
std::string formatBenchmarkDataParametersLine(const BenchmarkResult& result);

/**
 * @brief 활성 전송 함수(tf) 모델 키·해시·해상도·업로드 상태를 key=value 한 줄로 만든다 (6-C3).
 */
[[nodiscard]]
std::string formatBenchmarkTransferFunctionLine(const BenchmarkResult& result);

/**
 * @brief 메모리 피크 통계를 key=value 한 줄로 만든다.
 */
[[nodiscard]]
std::string formatBenchmarkMemoryLine(const BenchmarkResult& result,
                                      const ::nxt::renderer::RendererGraphStats& graphStats);

/**
 * @brief 구간별 중앙값·p95를 한 줄 문자열로 만든다.
 */
[[nodiscard]]
std::string formatSegmentsLine(const FrameSummary& summary, int precision);

/**
 * @brief 주기적 frame 요약을 key=value 한 줄로 만든다.
 */
[[nodiscard]]
std::string formatFrameSummaryLine(const FrameSummary& summary, const ::nxt::renderer::RendererGraphStats& graphStats,
                                   bool profilerEnabled);

} // namespace nxt::engine
