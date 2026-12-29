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
    vec4 uAmbient;
} frame;

// 5-A4: bindless를 끄면 per-texture descriptor set과 함께 96바이트 push constant를 쓴다.
layout(push_constant) uniform ObjectPushConstants {
    // World 공간은 모델 행렬, Clip 공간은 기존 clip 변환이다 (params.w로 구분).
    mat4 uTransform;
    vec4 color;
    // x=texture 사용 여부, y=metallic, z=roughness, w=공간(0=World, 1=Clip).
    vec4 params;
} object;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) flat out float fragUseTexture;
layout(location = 3) out vec3 fragNormal;   // 뷰 공간 노멀
layout(location = 4) out vec3 fragViewPos;  // 뷰 공간 위치
layout(location = 5) flat out float fragClipSpace; // 1이면 clip 공간 회귀 경로
layout(location = 6) out vec3 fragWorldPos;      // 4-C2: 월드 공간 위치 (shadow sampling용)
layout(location = 7) out vec3 fragWorldNormal;   // 4-C2: 월드 공간 노멀 (normal offset용)

void main() {
    vec4 worldPos = object.uTransform * vec4(inPosition, 1.0);
    vec4 position = worldPos;

    // Clip 공간 회귀 경로는 이미 clip 좌표이므로 프레임 행렬을 곱하지 않는다.
    gl_Position = (object.params.w > 0.5) ? position : (frame.uViewProjection * position);

    fragColor = object.color.rgb;
    fragTexCoord = inTexCoord;
    fragUseTexture = object.params.x;
    fragClipSpace = (object.params.w > 0.5) ? 1.0 : 0.0;

    // 노멀 없는 메시는 +Z 기본 노멀로 대체한다.
    vec3 inputNormal = (dot(inNormal, inNormal) > 1e-8) ? inNormal : vec3(0.0, 0.0, 1.0);

    // 월드 공간 노멀 (normal offset용)
    mat3 normalMatrix = transpose(inverse(mat3(object.uTransform)));
    vec3 worldNormal = normalMatrix * inputNormal;
    fragWorldNormal = (dot(worldNormal, worldNormal) > 1e-8) ? normalize(worldNormal) : vec3(0.0, 0.0, 1.0);

    // 월드 공간 위치 (shadow sampling용)
    fragWorldPos = worldPos.xyz / worldPos.w;

    // 뷰 공간 변환 (기존 조명 계산용)
    mat3 viewNormalMatrix = transpose(inverse(mat3(frame.uView * object.uTransform)));
    vec3 viewNormal = viewNormalMatrix * inputNormal;
    fragNormal = (dot(viewNormal, viewNormal) > 1e-8) ? normalize(viewNormal) : vec3(0.0, 0.0, 1.0);

    vec4 viewPos = frame.uView * worldPos;
    fragViewPos = viewPos.xyz / viewPos.w;
}
