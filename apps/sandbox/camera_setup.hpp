#pragma once

#include <cstddef>
#include <nxt/engine/engine.hpp>
#include <nxt/renderer/camera/camera.hpp>
#include "options.hpp"

namespace nxt::sandbox {

/// @brief 라디안을 도로 바꾸는 배율이다. 측정 로그를 사람이 읽기 쉽게 남긴다.
inline constexpr float kRadiansToDegrees = 180.0f / renderer::kPiRadians;

/**
 * @brief 절대 카메라와 투영 파라미터를 엔진 카메라에 적용한다 (3-B4, 3-D1).
 *
 * 지정된 값만 덮어쓰고 전체 카메라를 계약으로 검사한다. 하나라도 어기면
 * 카메라를 바꾸지 않고 false를 돌려준다. eye를 지정하지 않았으면 시작 자세를
 * 기준면(y=0) 위로 올린다 (4-A5).
 *
 * @param[in,out] engine  카메라를 가진 엔진.
 * @param[in]     options 명령행 옵션.
 * @return 적용·검증에 성공하면 true.
 */
[[nodiscard]]
bool applyCameraOptions(engine::Engine& engine, const Options& options);

/**
 * @brief 측정 프레임마다 카메라를 조금 움직여 행렬이 매 프레임 바뀌게 한다 (3-A4).
 *
 * 부호를 매 프레임 뒤집어 두 상태를 오가게 한다. 한 방향으로 누적하면 씬이
 * 프러스텀 밖으로 나가 draw call 수가 달라져 프레임 비용 비교가 흐려진다.
 *
 * @param[in,out] camera         움직일 카메라.
 * @param[in]     motion         적용할 동작. None이면 아무것도 하지 않는다.
 * @param[in]     measuredFrame  0부터 세는 측정 프레임 번호. 부호를 정한다.
 */
void applyCameraMotion(renderer::Camera& camera, CameraMotion motion, std::size_t measuredFrame);

/**
 * @brief --camera-move를 적용한다 (3-A2). eye와 target을 함께 옮긴다.
 *
 * @return 이동이 적용되면 true.
 */
[[nodiscard]]
bool applyCameraMove(engine::Engine& engine, const Options& options);

/**
 * @brief 카메라 측정 정책(동작·FOV·범위·피처)과 입력 안내를 로그에 남긴다 (3-A4, 3-B4, 3-A5).
 */
void logCameraSettings(const Options& options);

} // namespace nxt::sandbox
