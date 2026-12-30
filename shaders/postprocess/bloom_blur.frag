#version 450

// 5-D4: separable Gaussian blur 한 방향 패스이다.
// pc.params.xy가 (1,0)이면 수평, (0,1)이면 수직이다.
layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(push_constant) uniform Params {
    vec4 params; // xy=blur direction
    vec4 extent; // xy=출력 해상도
}
pc;

layout(location = 0) out vec4 outColor;

void main() {
    const vec2 uv = gl_FragCoord.xy / max(pc.extent.xy, vec2(1.0));
    const vec2 texel = 1.0 / max(pc.extent.xy, vec2(1.0));
    const vec2 offset = pc.params.xy * texel;

    vec3 sum = texture(uSource, uv).rgb * 0.2270270;
    sum += texture(uSource, uv + offset * 1.0).rgb * 0.1945946;
    sum += texture(uSource, uv - offset * 1.0).rgb * 0.1945946;
    sum += texture(uSource, uv + offset * 2.0).rgb * 0.1216216;
    sum += texture(uSource, uv - offset * 2.0).rgb * 0.1216216;
    sum += texture(uSource, uv + offset * 3.0).rgb * 0.0540540;
    sum += texture(uSource, uv - offset * 3.0).rgb * 0.0540540;
    sum += texture(uSource, uv + offset * 4.0).rgb * 0.0162162;
    sum += texture(uSource, uv - offset * 4.0).rgb * 0.0162162;
    outColor = vec4(sum, 1.0);
}
