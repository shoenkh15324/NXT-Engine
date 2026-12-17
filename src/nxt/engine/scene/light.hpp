#pragma once

#include <nxt/math/vec3.hpp>

namespace nxt::engine {

/**
 * @brief 방향광 하나에 대한 서술이다.
 *
 * engine/scene이 소유하고 프레임마다 renderer의 FrameUniforms로 복사된다.
 * 값의 단위와 색 공간:
 * - direction은 월드 공간 단위 벡터(표면에서 광원으로 향하는 방향).
 * - color는 선형 RGB이며 각 성분 0~1.
 * - intensity는 광도 배율(선형). color와 곱해 final radiance가 된다.
 * - ambient는 상수 ambient 조도(선형 RGB). 0~1 범위 권장.
 */
struct DirectionalLight {
    /// @brief 월드 공간에서 표면 -> 광원 방향 단위 벡터이다. 기본값은 위쪽 대각선이다.
    math::Vec3 direction{0.408f, 0.816f, 0.408f};

    /// @brief 선형 RGB 광원 색이다.
    math::Vec3 color{1.0f, 1.0f, 1.0f};

    /// @brief 광도 배율이다. color와 곱해 최종 복사도가 된다.
    float intensity{1.0f};

    /// @brief 상수 ambient 조도이다(선형 RGB). 재질 base color에 곱해진다.
    math::Vec3 ambient{0.03f, 0.03f, 0.03f};
};

} // namespace nxt::engine
