#pragma once

#include <cstdint>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/mesh/mesh_handle.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>

namespace nxt::renderer {

/// @brief SceneProxy의 transform과 bounds가 사는 좌표 공간이다.
enum class ObjectSpace : std::uint8_t {
    /// @brief Clip 공간. Phase 1의 10만 삼각형 회귀 모드가 쓴다.
    Clip = 0,

    /// @brief 월드 공간. glTF GPU Mesh 경로가 쓴다.
    World,
};

/**
 * @brief 논리 씬에서 renderer로 넘어온 물체 하나의 렌더링 스냅샷이다.
 *
 * renderer가 소유하며 GPU Mesh·Texture 핸들만 보관한다. engine의 SceneObject를
 * 참조하지 않고, 변환 시점의 상태를 값으로 복사한다. 따라서 renderer는 engine
 * 헤더를 포함하지 않는다.
 *
 * @note 값 타입이다. World가 vector로 소유한다.
 */
struct SceneProxy {
    ///@brief World 공간에서는 모델 행렬, Clip 공간에서는 오브젝트 -> clip 변환이다.
    math::Mat4 model{};

    /// @brief model을 적용한 뒤의 축 정렬 경계 상자이다.
    math::Aabb bounds{};

    /// @brief 프래그먼트의 base color factor이다.
    math::Vec3 color{1.0f, 1.0f, 1.0f};

    /// @brief 그릴 base color 텍스처 핸들이다. 무효면 color 단색으로 그린다.
    TextureHandle texture{};

    /// @brief 그릴 GPU Mesh 핸들이다. 무효면 단위 삼각형을 그린다.
    MeshHandle mesh{};

    /// @brief transform과 bounds의 공간이다.
    ObjectSpace space = ObjectSpace::Clip;

    /// @brief 금속성이다.
    float metallic{0.0f};

    /// @brief 거칠기이다.
    float roughness{1.0f};

    /// @brief 그림자 맵 캐스터와 그림자 행렬 경계에 포함할지 여부이다.
    ///        바닥면처럼 그림자를 받기만 하는 물체는 false로 둔다.
    bool castsShadow{true};
};

} // namespace nxt::renderer
