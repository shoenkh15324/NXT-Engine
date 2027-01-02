#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(push_constant) uniform UiPush {
    vec4 extent; // xy = 프레임버퍼 크기
}
pc;

layout(location = 0) out vec2 outUv;
layout(location = 1) out vec4 outColor;

void main() {
    const vec2 ndc =
        vec2((inPosition.x / max(pc.extent.x, 1.0)) * 2.0 - 1.0, (inPosition.y / max(pc.extent.y, 1.0)) * 2.0 - 1.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    outUv = inUv;
    outColor = inColor;
}
