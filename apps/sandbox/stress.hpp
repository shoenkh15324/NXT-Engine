#pragma once

#include "options.hpp"

#include <cstdint>
#include <nxt/engine/engine.hpp>

namespace nxt::sandbox {

/**
 * @brief 전환 스트레스에서 확인한 횟수이다.
 */
struct TransitionStressSummary {
    /// @brief 실제로 수행한 씬 전환 수이다.
    std::uint32_t transitions{0};

    /// @brief 손상 fixture만 요청한 씬 수이다.
    std::uint32_t corruptScenes{0};

    /// @brief 완료 전에 다음 전환을 주입한 횟수이다.
    std::uint32_t interruptedTransitions{0};
};

/**
 * @brief 정상·손상 씬을 섞어 전환하고 매 전환 뒤 자원 기준선 복귀를 확인한다 (2-C5).
 *
 * 엔진을 소유하지 않고 빌려 쓴다. 호출 전에 로딩 worker가 시작돼 있어야 한다.
 *
 * @param[in] engine  이미 만들어진 엔진.
 * @param[in] options 전환 수를 담은 옵션.
 * @return 모든 전환에서 CPU·GPU 자원이 기준선으로 돌아왔으면 true.
 */
[[nodiscard]]
bool runTransitionStress(engine::Engine& engine, const Options& options);

/**
 * @brief 로딩·업로드·전환 시점에 엔진 종료를 주입한다 (2-C5).
 *
 * 시점마다 엔진을 새로 만들고 요청을 넣은 뒤, 그 단계에서 소멸자로 정리한다.
 * AssetLoader::shutdown()이 CPU·GPU 예약 자원을 모두 비우는지 확인한다.
 *
 * @param[in] desc 셰이더·콘텐츠 루트를 담은 엔진 설정. 호출 동안 유효해야 한다.
 * @return 모든 주입에서 정리가 성공했으면 true.
 */
[[nodiscard]]
bool runShutdownStress(const engine::EngineDesc& desc);

/**
 * @brief 300프레임 렌더 수명 stress를 실행한다 (4-D5, 5-D6, 6-C4).
 *
 * 인스턴스 월드를 만든 뒤 워밍업 프레임에서 기준 스냅샷을 찍고,
 * 300프레임 동안 transient·descriptor·pipeline·shadow·인스턴스·indirect/bindless·IBL·후처리·
 * 데이터셋 자원이 기준선에서 변하지 않고 프레임 중 파이프라인이 생성되지 않는지 확인한다.
 * `--data on --data-path PATH`가 있으면 먼저 데이터셋을 예산 업로드로 Ready까지 진행하고
 * 로딩 중 프레임 진행·최대 프레임 시간과 Ready 후 기준선 복귀도 확인한다.
 *
 * @param[in,out] engine 비어 있는 엔진. 인스턴스 월드를 여기에 채운다.
 * @param[in] options 데이터셋 stress 여부와 경로를 담은 옵션.
 * @return 모든 프레임에서 자원 기준선이 유지되면 true.
 */
[[nodiscard]]
bool runFrameLifetimeStress(engine::Engine& engine, const Options& options);

} // namespace nxt::sandbox
