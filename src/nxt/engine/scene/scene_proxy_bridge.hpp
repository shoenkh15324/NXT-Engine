#pragma once

#include <nxt/engine/scene/material_snapshot.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/world/scene_proxy.hpp>

namespace nxt::engine {

/**
 * @brief 논리 씬 물체를 renderer 소유 SceneProxy로 복사한다.
 *
 * assets CPU 핸들 → renderer GPU 핸들 변환의 유일한 지점이다. renderer는 engine
 * 타입을 모르므로 변환은 engine 쪽에 둔다.
 *
 * @param[in] object         복사할 논리 물체. mesh·texture·material 필드는 쓰지 않는다.
 * @param[in] worldTransform 최종 변환. 메시 노드 변환이 이미 곱해진 값이다.
 * @param[in] worldBounds    최종 변환을 적용한 bounds.
 * @param[in] mesh           업로드가 끝난 GPU Mesh 핸들. 무효면 단위 삼각형.
 * @param[in] material       게시 시점에 확정한 재질 스냅샷.
 */
[[nodiscard]]
renderer::SceneProxy makeSceneProxy(const SceneObject& object, const math::Mat4& worldTransform,
                                    const math::Aabb& worldBounds, renderer::MeshHandle mesh,
                                    const MaterialSnapshot& material) noexcept;

} // namespace nxt::engine
