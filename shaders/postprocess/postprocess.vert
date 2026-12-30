#version 450

// 5-D4: postprocess render pass용 fullscreen triangle이다.
// 모든 픽셀을 덮으므로 vertex 출력 없이 gl_Position만 보낸다.
void main() {
    vec2 positions[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
}
