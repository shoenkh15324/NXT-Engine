#version 450

layout(location = 0) out vec2 clipPos;

void main() {
    vec2[] tri = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vec2 p = tri[gl_VertexIndex];
    gl_Position = vec4(p, 0.0, 1.0);
    clipPos = p;
}
