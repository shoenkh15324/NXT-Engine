#version 450

// 5-D4: HDR 씬과 bloom을 합성하고 exposure·ACES tonemap으로 LDR [0,1]을 만든다.
// 출력 부착물이 sRGB 형식이므로 선형→sRGB 변환은 하드웨어에서 한 번만 일어난다.
layout(set = 0, binding = 0) uniform sampler2D uHdrColor;
layout(set = 0, binding = 1) uniform sampler2D uBloom;

layout(push_constant) uniform Params {
    vec4 params; // x=exposure, y=bloomStrength
    vec4 extent; // xy=출력 해상도
}
pc;

layout(location = 0) out vec4 outColor;

vec3 acesTonemap(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
}

void main() {
    const vec2 uv = gl_FragCoord.xy / max(pc.extent.xy, vec2(1.0));
    const vec3 hdr = texture(uHdrColor, uv).rgb;
    const vec3 bloom = texture(uBloom, uv).rgb;
    const vec3 exposed = max((hdr + bloom * pc.params.y) * pc.params.x, vec3(0.0));
    outColor = vec4(clamp(acesTonemap(exposed), 0.0, 1.0), 1.0);
}
