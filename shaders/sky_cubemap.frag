#version 450

layout(push_constant) uniform SkyPushConstants {
    mat4 inverseViewProjection;
    vec4 zenith;
    vec4 horizon;
    vec4 ground;
    vec4 cameraPos;
}
sky;

layout(set = 0, binding = 0) uniform samplerCube uEnvironmentMap;

layout(location = 0) in vec2 clipPos;
layout(location = 0) out vec4 outColor;

void main() {
    // 절차적 하늘과 같은 역투영으로 world 방향을 만든 뒤 pre-filtered 큐브맵을 읽는다.
    vec4 nearPoint = sky.inverseViewProjection * vec4(clipPos, 0.0, 1.0);
    vec4 farPoint = sky.inverseViewProjection * vec4(clipPos, 1.0, 1.0);
    vec3 dir = normalize((farPoint.xyz / farPoint.w) - (nearPoint.xyz / nearPoint.w));

    vec3 col = textureLod(uEnvironmentMap, dir, 0.0).rgb;
    outColor = vec4((sky.cameraPos.w > 0.5) ? col.bgr : col, 1.0);
}
