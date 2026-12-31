#version 450

// 6-A2: compute가 갱신한 입자 위치 storage buffer를 그래픽스 vertex 단계에서 소비한다.
layout(std430, set = 0, binding = 0) readonly buffer ParticlePositions {
    vec4 positions[];
};

layout(location = 0) out vec2 vUv;

void main() {
    vec4 position = positions[gl_VertexIndex];
    gl_Position = vec4(position.xyz, 1.0);
    // 기본 데모에서 점 구름이 눈에 보이도록 4픽셀로 그린다.
    gl_PointSize = 4.0;
    vUv = position.xy * 0.5 + 0.5;
}
