#version 450

// 6-A2/6-A3: compute가 갱신한 입자 위치 storage buffer를 그래픽스 vertex 단계에서 소비한다.
layout(std430, set = 0, binding = 0) readonly buffer ParticlePositions {
    vec4 positions[];
};

layout(push_constant) uniform PushConstants {
    float halfWidthNdc;
    float halfHeightNdc;
}
pc;

layout(location = 0) out vec2 vUv;
layout(location = 1) out vec2 vQuad;

void main() {
    uint particleIndex = gl_VertexIndex / 6u;
    uint cornerIndex = gl_VertexIndex % 6u;

    // largePoints 미지원 장치(dzn 등)는 gl_PointSize를 1픽셀로 clamp한다.
    // 그래서 점 리스트 대신 삼각형 두 개로 빌보드 사각형을 만든다.
    vec2 corners[6] = vec2[](
        vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0),
        vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(1.0, 1.0));
    vec2 corner = corners[cornerIndex];

    vec4 position = positions[particleIndex];
    vec2 offset = vec2(corner.x * pc.halfWidthNdc, corner.y * pc.halfHeightNdc);
    gl_Position = vec4(position.xy + offset, position.z, 1.0);
    vUv = position.xy * 0.5 + 0.5;
    vQuad = corner;
}
