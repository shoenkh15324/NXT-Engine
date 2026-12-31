#version 450

// 6-A2: compute가 갱신한 입자 위치 storage buffer를 그래픽스 vertex 단계에서 소비한다.
layout(std430, set = 0, binding = 0) readonly buffer ParticlePositions {
    vec4 positions[];
};

layout(location = 0) out vec2 vUv;

void main() {
    vec4 position = positions[gl_VertexIndex];
    gl_Position = vec4(position.xyz, 1.0);
    gl_PointSize = 1.0;
    vUv = position.xy * 0.5 + 0.5;
}
