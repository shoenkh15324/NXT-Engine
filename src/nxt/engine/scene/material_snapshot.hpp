#pragma once

#include <nxt/math/vec3.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>

namespace nxt::engine {

/**
 * @brief 게시 시점에 확정한 재질 스냅샷이다.
 *
 * 재질 핸들이 유효하면 재질 서술에서, 아니면 SceneObject의 기존 필드에서 만든다.
 * 텍스처는 이미 GPU 핸들로 변환된 값을 담는다.
 *
 * @note 값 타입이다. 재질을 해제해도 이미 게시된 스냅샷은 유효하다.
 */
struct MaterialSnapshot {
    /// @brief base color factor (linear RGB)
    math::Vec3 baseColor{1.0f, 1.0f, 1.0f};

    /// @brief 예약된 GPU Texture 핸들. 무효면 단색.
    renderer::TextureHandle texture{};

    /// @brief 금속성이다. 4-B1에서는 값만 운반하고 조명은 4-B3에서 쓴다.
    float metallic{0.0f};

    /// @brief 거칠기이다. 4-B1에서는 값만 운반하고 조명은 4-B3에서 쓴다.
    float roughness{1.0f};
};

} // namespace nxt::engine
