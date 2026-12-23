#version 450

// per-vertex attributes (binding 0)
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;
layout(location = 2) in vec3 inNormal;

// per-instance attributes (binding 1)
layout(location = 3) in vec4 inTransform0;
layout(location = 4) in vec4 inTransform1;
layout(location = 5) in vec4 inTransform2;
layout(location = 6) in vec4 inTransform3;
layout(location = 7) in vec4 inColor;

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
    // instanced 경로에서는 사용하지 않지만 layout 호환을 위해 유지한다.
    mat4 uTransform;
    vec4 color;
    // x=texture 사용 여부, y=metallic, z=roughness, w=공간(0=World, 1=Clip).
    vec4 params;
} object;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) flat out float fragUseTexture;
layout(location = 3) out vec3 fragNormal;
layout(location = 4) out vec3 fragViewPos;
layout(location = 5) flat out float fragClipSpace;
layout(location = 6) out vec3 fragWorldPos;
layout(location = 7) out vec3 fragWorldNormal;

void main() {
    // Mat4는 column-major이므로 네 vec4가 그대로 mat4의 열이 된다.
    mat4 instanceTransform = mat4(inTransform0, inTransform1, inTransform2, inTransform3);

    vec4 worldPos = instanceTransform * vec4(inPosition, 1.0);
    vec4 position = worldPos;

    gl_Position = (object.params.w > 0.5) ? position : (frame.uViewProjection * position);

    fragColor = inColor.rgb;
    fragTexCoord = inTexCoord;
    fragUseTexture = object.params.x;
    fragClipSpace = (object.params.w > 0.5) ? 1.0 : 0.0;

    // 노멀 없는 메시는 +Z 기본 노멀로 대체한다.
    vec3 inputNormal = (dot(inNormal, inNormal) > 1e-8) ? inNormal : vec3(0.0, 0.0, 1.0);

    mat3 normalMatrix = transpose(inverse(mat3(instanceTransform)));
    vec3 worldNormal = normalMatrix * inputNormal;
    fragWorldNormal = (dot(worldNormal, worldNormal) > 1e-8) ? normalize(worldNormal) : vec3(0.0, 0.0, 1.0);

    fragWorldPos = worldPos.xyz / worldPos.w;

    mat3 viewNormalMatrix = transpose(inverse(mat3(frame.uView * instanceTransform)));
    vec3 viewNormal = viewNormalMatrix * inputNormal;
    fragNormal = (dot(viewNormal, viewNormal) > 1e-8) ? normalize(viewNormal) : vec3(0.0, 0.0, 1.0);

    vec4 viewPos = frame.uView * worldPos;
    fragViewPos = viewPos.xyz / viewPos.w;
}
