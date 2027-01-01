#pragma once

#include <cstdint>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/scene/object_push_constants.hpp>
#include <nxt/renderer/texture/texture_sampler.hpp>
#include <optional>
#include <span>
#include <string>

namespace nxt::renderer {

/// @brief compute 패스가 만든 후처리 gain 이미지를 받는 fragment set 번호다 (5-C3).
inline constexpr std::uint32_t kPostProcessOutputSet = 3;

/// @brief 후처리 gain sampled image binding 번호다 (5-C3).
inline constexpr std::uint32_t kPostProcessOutputBinding = 0;

/// @brief 다중 간접 draw의 오브젝트 레코드 storage buffer set 번호다 (5-C5).
inline constexpr std::uint32_t kObjectRecordSet = 4;

/// @brief 오브젝트 레코드 storage buffer binding 번호다 (5-C5).
inline constexpr std::uint32_t kObjectRecordBinding = 0;

/// @brief IBL 환경 계약을 받는 fragment set 번호다 (5-D1).
inline constexpr std::uint32_t kIblSet = 5;

/// @brief irradiance cubemap binding 번호다.
inline constexpr std::uint32_t kIblIrradianceBinding = 0;

/// @brief pre-filtered environment cubemap binding 번호다.
inline constexpr std::uint32_t kIblPrefilteredBinding = 1;

/// @brief BRDF LUT binding 번호다.
inline constexpr std::uint32_t kIblBrdfLutBinding = 2;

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
 * instanced=false이면 location 0~2만 검사한다.
 * instanced=true이면 location 3~7의 vec4 인스턴스 속성까지 검사한다.
 * bindless=true이면 80바이트 push constant를, false이면 96바이트 per-texture
 * push constant를 기대한다 (5-A4).
 * indirect=true이면 다중 간접 draw 셰이더로 보고 4바이트 세그먼트 기준 push constant와
 * set 4, binding 0의 오브젝트 레코드 storage buffer를 검사한다 (5-C5).
 */
[[nodiscard]]
std::optional<std::string> validateSceneVertexShader(std::span<const std::uint32_t> words, bool instanced = false,
                                                     bool bindless = true, bool indirect = false);

/**
 * @brief 프래그먼트 셰이더가 씬 패스 계약과 맞는지 검사한다.
 *
 * bindless=true이면 base color sampled image 배열이 set kBaseColorTextureSet,
 * binding kBaseColorTextureBinding에 있고, MaterialBuffer uniform block이 set
 * kBaseColorTextureSet, binding kMaterialBufferBinding에 kMaterialBufferSize 크기로
 * 있어야 한다. bindless=false이면 같은 set/binding에 단일 sampler2D가 있어야 하고
 * MaterialBuffer는 없어야 한다 (5-A4). 두 경우 모두 그림자 맵 비교 샘플러가
 * set kShadowParamsSet, binding kShadowMapBinding에 있고, ShadowParams uniform
 * block이 set kShadowParamsSet, binding kShadowParamsBinding에 kShadowParamsSize
 * 크기로 있어야 한다.
 *
 * indirect=true이면 다중 간접 draw 셰이더로 보고 bindless에서도 MaterialBuffer
 * uniform block을 필수로 요구하지 않는다 (5-C5).
 *
 * @return 문제가 없으면 std::nullopt, 있으면 첫 불일치 설명.
 */
[[nodiscard]]
std::optional<std::string> validateSceneFragmentShader(std::span<const std::uint32_t> words, bool bindless = true,
                                                       bool indirect = false, bool ibl = false);

} // namespace nxt::renderer
