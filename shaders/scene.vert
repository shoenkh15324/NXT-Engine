#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;
layout(location = 2) in vec3 inNormal;

// set 0, binding 0은 프레임 공통 uniform이다 (frame_uniforms.hpp와 같은 배치).
layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 uView;
    mat4 uProjection;
    mat4 uViewProjection;
    vec4 uLightDirection;
    vec4 uLightColor;
    vec4 uCameraPosition;
} frame;

layout(push_constant) uniform ObjectPushConstants {
    // World 공간은 모델 행렬, Clip 공간은 기존 clip 변환이다 (params.w로 구분).
    mat4 uTransform;
    vec4 color;
    // x: base color 텍스처를 샘플링할지 여부. y: metallic. z: roughness. w: 공간(0=World, 1=Clip).
    vec4 params;
} object;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) flat out float fragUseTexture;
layout(location = 3) out vec3 fragNormal;

void main() {
    vec4 position = object.uTransform * vec4(inPosition, 1.0);
    // Clip 공간 회귀 경로는 이미 clip 좌표이므로 프레임 행렬을 곱하지 않는다.
    gl_Position = (object.params.w > 0.5) ? position : (frame.uViewProjection * position);
    fragColor = object.color.rgb;
    fragTexCoord = inTexCoord;
    fragUseTexture = object.params.x;
    fragNormal = inNormal;
}
