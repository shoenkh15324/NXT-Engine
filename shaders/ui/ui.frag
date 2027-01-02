#version 450

layout(set = 0, binding = 0) uniform sampler2D uFontAtlas;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;

layout(location = 0) out vec4 outColor;

void main() {
    const vec4 texel = texture(uFontAtlas, inUv);
    outColor = texel * inColor;
}
