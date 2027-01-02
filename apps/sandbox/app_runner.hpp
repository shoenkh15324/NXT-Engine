#pragma once

#include <cstdint>
#include <nxt/engine/engine.hpp>
#include <string>

#include "options.hpp"

namespace nxt::sandbox {

/// @brief 실행 모드(벤치마크/대화형)가 공유하는 문맥이다.
struct RunContext {
    engine::Engine& engine;
    const Options& options;
    SceneKind sceneKind = SceneKind::Demo;
    std::uint64_t fixtureHash = 0;
    assets::dataset::DatasetId dataset{};
};

/**
 * @brief 예약한 캡처가 있으면 꺼내 로그·PPM·JSON으로 남긴다 (3-D0-2).
 *
 * @return 캡처 해시 문자열. 캡처가 없으면 빈 문자열이다.
 */
[[nodiscard]]
std::string finishCapture(const RunContext& context);

/**
 * @brief 벤치마크 헤더를 찍고 정해진 프레임만 측정해 리포트를 남긴다.
 *
 * @return 성공하면 0, 실패하면 1.
 */
int runBenchmarkMode(const RunContext& context);

/**
 * @brief 창이 닫힐 때까지 대화형으로 실행한다.
 *
 * @return 성공하면 0, 실패하면 1.
 */
int runInteractiveMode(const RunContext& context);

} // namespace nxt::sandbox
