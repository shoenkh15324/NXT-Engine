#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/frame_context.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>

namespace nxt::renderer {

FrameUniforms makeFrameUniforms(const FrameContext& context) noexcept {
    FrameUniforms uniforms{};

    uniforms.view = context.view;
    uniforms.projection = context.projection;
    uniforms.viewProjection = context.projection * context.view;

    // lightDirection: xyz는 뷰 공간에서 표면 → 광원 방향, w는 예약(0)
    uniforms.lightDirection[0] = context.lightDirection.x;
    uniforms.lightDirection[1] = context.lightDirection.y;
    uniforms.lightDirection[2] = context.lightDirection.z;
    uniforms.lightDirection[3] = 0.0f;

    // lightColor: rgb는 선형 광원 색, w는 예약(1.0)
    uniforms.lightColor[0] = context.lightColor.x;
    uniforms.lightColor[1] = context.lightColor.y;
    uniforms.lightColor[2] = context.lightColor.z;
    uniforms.lightColor[3] = 1.0f;

    // cameraPosition: xyz는 월드 공간 카메라 위치, w는 예약
    uniforms.cameraPosition[0] = context.cameraPosition.x;
    uniforms.cameraPosition[1] = context.cameraPosition.y;
    uniforms.cameraPosition[2] = context.cameraPosition.z;
    uniforms.cameraPosition[3] = 0.0f;

    // 4-B3: ambient 복사
    uniforms.ambient[0] = context.ambient.x;
    uniforms.ambient[1] = context.ambient.y;
    uniforms.ambient[2] = context.ambient.z;
    uniforms.ambient[3] = 0.0f;

    return uniforms;
}

} // namespace nxt::renderer
