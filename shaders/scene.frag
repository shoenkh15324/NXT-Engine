#version 450

// set 1, binding 0은 renderer의 base color 텍스처이다 (texture_sampler.hpp와 같다).
layout(set = 1, binding = 0) uniform sampler2D baseColorTexture;

layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) flat in float fragUseTexture;
layout(location = 3) in vec3 fragNormal;
layout(location = 4) in vec3 fragViewPos;
layout(location = 5) flat in float fragClipSpace;

layout(location = 0) out vec4 outColor;

// FrameUniforms와 같은 배치로 접근
layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 uView;
    mat4 uProjection;
    mat4 uViewProjection;
    vec4 uLightDirection;
    vec4 uLightColor;
    vec4 uCameraPosition;
    vec4 uAmbient;
} frame;

// push constant에서 metallic, roughness 받음
layout(push_constant) uniform ObjectPushConstants {
    mat4 uTransform;
    vec4 color;
    vec4 params;
} object;

const float PI = 3.14159265359;

// GGX Normal Distribution Function
float ggxD(float ndoth, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    denom = max(denom, 1e-5);
    return a2 / (PI * denom * denom);
}

// Schlick-GGX Geometry Function
float ggxG(float ndotv, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float denom = ndotv * (1.0 - k) + k;
    return ndotv / max(denom, 1e-5);
}

// Fresnel-Schlick
vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(1.0 - cosTheta, 5.0);
}

void main() {
    // Base color 구성
    vec3 baseColor = fragColor;
    if (fragUseTexture > 0.5) {
        // sRGB image를 읽으므로 Vulkan이 자동으로 선형화한다. UV는 뒤집지 않는다.
        baseColor *= texture(baseColorTexture, fragTexCoord).rgb;
    }

    // Clip 공간 회귀 경로(10만 삼각형)는 조명 이전의 단색 출력을 유지한다 (4-B3).
    if (fragClipSpace > 0.5) {
        outColor = vec4(baseColor, 1.0);
        return;
    }

    // 재질 파라미터
    float metallic = object.params.y;
    float roughness = max(object.params.z, 0.04); // 최소 roughness clamp

    // F0 계산 (dielectric: 0.04, metallic: baseColor)
    vec3 f0 = mix(vec3(0.04), baseColor, metallic);

    // 뷰 방향 (뷰 공간에서 카메라는 원점, 표면에서 카메라 방향 = -normalize(fragViewPos))
    vec3 V = normalize(-fragViewPos);
    // 노멀 (이미 뷰 공간, 정규화됨)
    vec3 N = normalize(fragNormal);
    // 광원 방향 (뷰 공간, 이미 정규화됨, uLightDirection.xyz는 표면 → 광원)
    vec3 L = normalize(frame.uLightDirection.xyz);
    // Half vector
    vec3 H = normalize(V + L);

    // N·L, N·V, N·H 계산
    float ndotl = max(dot(N, L), 0.0);
    float ndotv = max(dot(N, V), 0.0);
    float ndoth = max(dot(N, H), 0.0);
    float vdoth = max(dot(V, H), 0.0);

    // 조명 활성화 여부 (lightColor가 0이면 조명 끔)
    bool lightingEnabled = (frame.uLightColor.x + frame.uLightColor.y + frame.uLightColor.z) > 0.0;

    vec3 radiance = vec3(0.0);

    if (lightingEnabled) {
        // Lambert diffuse (metallic 표면은 diffuse 없음)
        vec3 diffuse = baseColor * (1.0 - metallic) / PI;
        radiance += diffuse * ndotl * frame.uLightColor.rgb;

        // GGX specular
        float d = ggxD(ndoth, roughness);
        float g = ggxG(ndotv, roughness) * ggxG(ndotl, roughness);
        vec3 f = fresnelSchlick(vdoth, f0);

        vec3 specular = (d * g * f) / (4.0 * ndotv * ndotl + 1e-5);
        radiance += specular * ndotl * frame.uLightColor.rgb;
    }

    // Ambient (상수, 항상 적용)
    radiance += baseColor * frame.uAmbient.rgb;

    // Tone mapping은 swapchain sRGB가 하드웨어 처리하므로 생략
    outColor = vec4(radiance, 1.0);
}
