#version 450

layout(push_constant) uniform SkyPushConstants {
    mat4 inverseViewProjection;
    vec4 zenith;
    vec4 horizon;
    vec4 ground;
    vec4 cameraPos;
}
sky;

layout(location = 0) in vec2 clipPos;
layout(location = 0) out vec4 outColor;

float hash12(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453123);
}

float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1.0, 0.0)), f.x),
               mix(hash12(i + vec2(0.0, 1.0)), hash12(i + vec2(1.0, 1.0)), f.x), f.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * valueNoise(p);
        p = p * 2.03 + vec2(17.3, 9.1);
        a *= 0.5;
    }
    return v;
}

void main() {
    // near와 far를 각각 역투영해 광선을 만든다. 직교 투영에서도 평행 광선이 된다.
    vec4 nearPoint = sky.inverseViewProjection * vec4(clipPos, 0.0, 1.0);
    vec4 farPoint = sky.inverseViewProjection * vec4(clipPos, 1.0, 1.0);
    vec3 dir = normalize((farPoint.xyz / farPoint.w) - (nearPoint.xyz / nearPoint.w));

    float h = dir.y;
    vec3 above = mix(sky.horizon.rgb, sky.zenith.rgb, pow(clamp(h, 0.0, 1.0), 0.6));
    vec3 below = mix(sky.horizon.rgb, sky.ground.rgb, clamp(-h * 4.0, 0.0, 1.0));
    vec3 col = h >= 0.0 ? above : below;

    // 태양 주변의 은은한 산란 빛이다. 위치가 바뀌어도 방향만으로 정해진다.
    const vec3 sunDir = normalize(vec3(-0.45, 0.5, -0.75));
    const float sunAmt = max(dot(dir, sunDir), 0.0);
    const vec3 sunTint = mix(vec3(1.0), sky.horizon.rgb, 0.35);
    col += sunTint * (pow(sunAmt, 350.0) * 1.2 + pow(sunAmt, 8.0) * 0.18);

    // 절차적 구름: 방향을 평면에 투영해 만든 노이즈 패턴이다.
    if (h > 0.0) {
        vec2 cuv = dir.xz / max(h, 0.03) * 1.4;
        float cov = smoothstep(0.55, 0.78, fbm(cuv));
        vec3 cloudCol = mix(sky.horizon.rgb, vec3(1.0), 0.45) * (0.8 + 0.35 * pow(sunAmt, 2.0));
        float cloudFade = smoothstep(0.02, 0.3, h);
        col = mix(col, cloudCol, cov * 0.45 * cloudFade);
    }

    // 지평선 헤이즈: 수평 근처를 지평선 색으로 녹인다.
    col = mix(col, sky.horizon.rgb * 1.05, exp(-abs(h) * 9.0) * 0.65);

    outColor = vec4((sky.cameraPos.w > 0.5) ? col.bgr : col, 1.0);
}
