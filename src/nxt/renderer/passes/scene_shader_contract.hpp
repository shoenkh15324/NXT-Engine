#pragma once

#include <cstdint>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/object_push_constants.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <optional>
#include <span>
#include <string>

namespace nxt::renderer {

/**
 * @brief 현재 씬 셰이더가 기대하는 인터페이스를 시작 시 검증한다.
 *
 * 외부 리플렉션 라이브러리는 쓰지 않는다. 대신 SPIR-V에서 이 렌더러가 실제로
 * 쓰는 항목(정점 입력 location과 성분 수, push constant 크기, fragment 샘플러의
 * set/binding)만 읽어 계약 상수와 대조한다. 어긋나면 일반화된 리포트 대신
 * 첫 불일치를 담은 오류 문자열을 반환한다. 재질 descriptor가 늘어나는
 * 4-B에서는 검증 항목을 그때 확장한다.
 */

/**
 * @brief 정점 셰이더가 씬 패스 계약과 맞는지 검사한다.
 *
 * 기대값: location 0은 float vec3, location 1은 float vec2,
 * location 2는 float vec3, push constant 블록 크기는 kObjectPushConstantSize,
 * uniform storage 변수가 set kFrameUniformSet / binding kFrameUniformBinding에
 * 정확히 하나 있고 그 블록 크기는 kFrameUniformSize이다 (4-B2).
 *
 * @return 문제가 없으면 std::nullopt, 있으면 첫 불일치 설명.
 */
[[nodiscard]]
std::optional<std::string> validateSceneVertexShader(std::span<const std::uint32_t> words);

/**
 * @brief 프래그먼트 셰이더가 씬 패스 계약과 맞는지 검사한다.
 *
 * 기대값: base color sampled image가 set kBaseColorTextureSet, binding
 * kBaseColorTextureBinding에 있고, 그림자 맵 비교 샘플러가 set kShadowParamsSet,
 * binding kShadowMapBinding에 있으며, ShadowParams uniform block이 set
 * kShadowParamsSet, binding kShadowParamsBinding에 kShadowParamsSize 크기로 있다.
 *
 * @return 문제가 없으면 std::nullopt, 있으면 첫 불일치 설명.
 */
[[nodiscard]]
std::optional<std::string> validateSceneFragmentShader(std::span<const std::uint32_t> words);

} // namespace nxt::renderer
