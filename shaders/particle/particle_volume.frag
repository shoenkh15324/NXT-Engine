#version 450

// 6-A2: compute가 갱신한 볼륨 밀도 이미지를 그래픽스 fragment 단계에서 소비한다.
layout(set = 0, binding = 1) uniform sampler2D uVolumeDensity;

layout(location = 0) in vec2 vUv;
layout(location = 1) in vec2 vQuad;
layout(location = 0) out vec4 outColor;

void main() {
    // 사각형 안을 원형 발광으로 잘라 어두운 배경과 따뜻한 메시 위에서도 잘 보이게 한다.
    if (dot(vQuad, vQuad) > 1.0) {
        discard;
    }
    float density = clamp(texture(uVolumeDensity, vUv).r, 0.0, 1.0);
    float glow = 0.45 + 0.55 * density;
    outColor = vec4(vec3(0.30, 0.95, 1.00) * glow, 1.0);
}
