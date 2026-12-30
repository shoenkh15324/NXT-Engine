#version 450

// 5-D4: HDR 씬에서 bright 영역을 threshold-knee로 추출한다.
// 출력은 half-resolution bloom 텍스처이다.
layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(push_constant) uniform Params {
    vec4 params; // x=threshold, y=knee
    vec4 extent; // xy=출력 해상도
}
pc;

layout(location = 0) out vec4 outColor;

void main() {
    const vec2 uv = gl_FragCoord.xy / max(pc.extent.xy, vec2(1.0));
    const vec3 color = texture(uSource, uv).rgb;
    const float brightness = max(color.r, max(color.g, color.b));
    const float threshold = pc.params.x;
    const float knee = max(pc.params.y, 1.0e-4);

    const float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    const float softContribution = (soft * soft) / (4.0 * knee);
    const float contribution = max(softContribution, brightness - threshold) / max(brightness, 1.0e-4);
    outColor = vec4(color * contribution, 1.0);
}
