#version 450

// 6-A2: compute가 갱신한 볼륨 밀도 이미지를 그래픽스 fragment 단계에서 소비한다.
layout(set = 0, binding = 1) uniform sampler2D uVolumeDensity;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    float density = clamp(texture(uVolumeDensity, vUv).r, 0.0, 1.0);
    float glow = 0.2 + 0.8 * density;
    outColor = vec4(vec3(0.95, 0.72, 0.28) * glow, 1.0);
}
