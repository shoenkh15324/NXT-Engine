#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/frame_context.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>

namespace nxt::renderer {

FrameUniforms makeFrameUniforms(const FrameContext& context) noexcept {
    // 카메라는 뷰 행렬이 원점을 옮긴 위치이다. EnvironmentPass 그리드와 같은 계산이다.
    const math::Vec3 cameraPosition = math::transformPoint(math::inverse(context.view), math::Vec3{});
    return FrameUniforms{
        .view = context.view,
        .projection = context.projection,
        .viewProjection = context.projection * context.view,
        // 4-B2 자리표시자이다. 4-B3이 engine의 방향광 서술로 바꾼다.
        .lightDirection = {0.0f, -10.f, 0.0f, 1.0f},
        .lightColor = {1.0f, 1.0f, 1.0f, 0.03f},
        .cameraPosition = {cameraPosition.x, cameraPosition.y, cameraPosition.z, 0.0f},
    };
}

} // namespace nxt::renderer
