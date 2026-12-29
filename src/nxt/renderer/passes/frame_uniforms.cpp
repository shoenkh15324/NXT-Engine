#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>

namespace nxt::renderer {

FrameUniforms makeFrameUniforms(const FrameContext& context) noexcept {
    FrameUniforms uniforms{};

    uniforms.view = context.view;
    uniforms.projection = context.projection;
    uniforms.viewProjection = context.projection * context.view;

    // lightDirection: xyz는 뷰 공간에서 표면 → 광원 방향, w는 예약(0)
    uniforms.lightDirection = {context.lightDirection.x, context.lightDirection.y, context.lightDirection.z, 0.0f};

    // lightColor: rgb는 선형 광원 색, w는 예약(1.0)
    uniforms.lightColor = {context.lightColor.x, context.lightColor.y, context.lightColor.z, 1.0f};

    // cameraPosition: xyz는 월드 공간 카메라 위치, w는 예약(0) — ScenePass가 IBL 최대 LOD로 덮어쓴다.
    uniforms.cameraPosition = {context.cameraPosition.x, context.cameraPosition.y, context.cameraPosition.z, 0.0f};

    // 4-B3: ambient 복사 (w는 렌더 대상에 따라 ScenePass가 스왑 플래그로 덮어쓴다)
    uniforms.ambient = {context.ambient.x, context.ambient.y, context.ambient.z, 0.0f};

    return uniforms;
}

} // namespace nxt::renderer
