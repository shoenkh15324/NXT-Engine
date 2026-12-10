#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;

layout(push_constant) uniform ObjectPushConstants {
    mat4 transform;
    vec4 color;
    // x: base color 텍스처를 샘플링할지 여부. 나머지는 예약이다.
    vec4 params;
}
object;

// set 1은 프레임 공통 카메라 행렬이다. set 0은 base color 텍스처가 쓴다.
layout(set = 1, binding = 0) uniform FrameUniforms {
    mat4 uView;
    mat4 uProjection;
} frame;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) flat out float fragUseTexture;

void main() {
    vec4 local = object.transform * vec4(inPosition, 1.0);
    // params.y가 1이면 월드 공간이므로 뷰·투영을 적용한다. Clip 공간(0)은
    // Phase 1 회귀 경로라 object.transform만 쓴다.
    gl_Position = (object.params.y > 0.5) ? (frame.uProjection * frame.uView * local) : local;
    fragColor = object.color.rgb;
    fragTexCoord = inTexCoord;
    fragUseTexture = object.params.x;
}
