#version 450

// set 1, binding 0은 base color 텍스처 배열이다 (5-A2, material_set.hpp와 같다).
layout(set = 1, binding = 0) uniform sampler2D baseColorTextures[64];

// set 1, binding 1은 재질 스칼라 배열이다.
struct MaterialData {
    vec4 baseColorFactor;
    vec4 params; // x=metallic, y=roughness, z=useTexture
};

layout(set = 1, binding = 1) uniform MaterialBuffer {
    MaterialData materials[64];
}
materialBuffer;

layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) flat in float fragUseTexture;
layout(location = 3) in vec3 fragNormal;
layout(location = 4) in vec3 fragViewPos;
layout(location = 5) flat in float fragClipSpace;
layout(location = 6) in vec3 fragWorldPos;
layout(location = 7) in vec3 fragWorldNormal;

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
}
frame;

// push constant는 오브젝트 변환과 descriptor 배열 인덱스만 담는다 (5-A2).
layout(push_constant) uniform ObjectPushConstants {
    mat4 uTransform;
    uvec4 indices; // x=textureIndex, y=materialIndex, z=space, w=unused
}
object;

// set 2는 그림자 샘플링 파라미터와 비교 샘플러이다 (4-C2, shadow_params.hpp와 같은 배치).
layout(set = 2, binding = 0) uniform ShadowParams {
    mat4 uLightViewProjection;
    vec4 uShadowTexelSize; // xy: 그림자 맵 UV 기준 텍셀 크기(1/해상도)
    vec4 uBiasParams;      // x=constant, y=slope, z=clamp, w=normal offset 스케일
    vec4 uPcfParams;       // x=PCF 활성(0/1), y=샘플 수(9), z=그림자 활성(0/1)
}
shadow;

// 비교 샘플링용 그림자 맵이다. 뷰는 깊이 측면만 포함한다.
layout(set = 2, binding = 1) uniform sampler2DShadow uShadowMap;

// 5-C3: compute 패스가 기록한 1x1 후처리 gain(기본 중립 1.0)이다.
layout(set = 3, binding = 0) uniform sampler2D uPostProcessGain;

// 5-D1: 환경 광원 계약이다. set 5는 IBLProbe가 소유한다.
layout(set = 5, binding = 0) uniform samplerCube uIrradianceMap;
layout(set = 5, binding = 1) uniform samplerCube uPrefilteredMap;
layout(set = 5, binding = 2) uniform sampler2D uBrdfLut;

const float PI = 3.14159265359;

// 3×3 PCF 커널 오프셋이다.
const vec2 pcfOffsets[9] = vec2[](vec2(-1.0, -1.0), vec2(0.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 0.0), vec2(0.0, 0.0),
                                  vec2(1.0, 0.0), vec2(-1.0, 1.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

// 비교 샘플러로 그림자 가시도를 구한다.
// slope-scaled depth bias는 shadow.vert 파이프라인의 래스터라이저 상태가 적용하고,
// 여기서는 normal offset과 PCF만 처리한다.
float sampleShadow(vec3 worldPos, vec3 worldNormal) {
    // normal offset은 표면 노멀 방향으로 월드 위치를 옮겨 acne를 줄인다.
    vec3 sampleWorldPos = worldPos + normalize(worldNormal) * shadow.uBiasParams.w;
    vec4 lightPos = shadow.uLightViewProjection * vec4(sampleWorldPos, 1.0);
    lightPos.xyz /= lightPos.w;

    vec2 shadowUV = lightPos.xy * 0.5 + 0.5;
    if (shadowUV.x < 0.0 || shadowUV.x > 1.0 || shadowUV.y < 0.0 || shadowUV.y > 1.0) {
        return 1.0;
    }
    // 그림자 맵의 깊이 범위 밖은 그림자가 아니라 유효한 가시로 처리한다.
    if (lightPos.z < 0.0 || lightPos.z > 1.0) {
        return 1.0;
    }

    if (shadow.uPcfParams.x > 0.5) {
        float shadowSum = 0.0;
        vec2 texelSize = shadow.uShadowTexelSize.xy;
        for (int i = 0; i < 9; ++i) {
            vec2 offsetUV = shadowUV + pcfOffsets[i] * texelSize;
            shadowSum += texture(uShadowMap, vec3(offsetUV, lightPos.z));
        }
        return shadowSum / 9.0;
    }
    return texture(uShadowMap, vec3(shadowUV, lightPos.z));
}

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

vec3 encodeOutputColor(vec3 color) {
    // offscreen RGBA→swapchain BGRA raw copy에서 채널 순서를 맞춘다.
    return (frame.uAmbient.w > 0.5) ? color.bgr : color;
}

vec3 evaluateIbl(vec3 worldPos, vec3 worldNormal, vec3 baseColor, float metallic, float roughness) {
    vec3 N = normalize(worldNormal);
    vec3 V = normalize(frame.uCameraPosition.xyz - worldPos);
    vec3 R = reflect(-V, N);
    float ndotv = max(dot(N, V), 0.0);
    // 5-D2: ScenePass가 실제 pre-filtered map 5밉 (128 ~ 8)의 최대 LOD
    float maxLod = max(frame.uCameraPosition.w, 0.0);

    vec3 irradiance = texture(uIrradianceMap, N).rgb;
    vec3 diffuse = baseColor * (1.0 - metallic) * irradiance;

    vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    vec2 brdf = texture(uBrdfLut, vec2(clamp(ndotv, 0.0, 1.0), clamp(roughness, 0.0, 1.0))).rg;
    vec3 prefiltered = textureLod(uPrefilteredMap, R, roughness * maxLod).rgb;
    vec3 specular = prefiltered * (f0 * brdf.x + vec3(brdf.y));
    return diffuse + specular;
}

void main() {
    const vec3 postProcessGain = texelFetch(uPostProcessGain, ivec2(0, 0), 0).rgb;
    // Base color 구성: 재질 배열의 factor와 bindless 텍스처를 곱한다.
    MaterialData material = materialBuffer.materials[int(object.indices.y)];
    vec3 baseColor = fragColor * material.baseColorFactor.rgb;
    if (material.params.z > 0.5) {
        // sRGB image를 읽으므로 Vulkan이 자동으로 선형화한다. UV는 뒤집지 않는다.
        baseColor *= texture(baseColorTextures[int(object.indices.x)], fragTexCoord).rgb;
    }

    // Clip 공간 회귀 경로(10만 삼각형)는 조명 이전의 단색 출력을 유지한다 (4-B3).
    if (fragClipSpace > 0.5) {
        outColor = vec4(encodeOutputColor(baseColor * postProcessGain), 1.0);
        return;
    }

    // 재질 파라미터
    float metallic = material.params.x;
    float roughness = max(material.params.y, 0.04); // 최소 roughness clamp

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
        // 그림자가 꺼져 있으면 sampling하지 않고 광원 기여를 그대로 받는다.
        float shadowFactor = 1.0;
        if (shadow.uPcfParams.z > 0.5) {
            shadowFactor = sampleShadow(fragWorldPos, fragWorldNormal);
        }

        // Lambert diffuse (metallic 표면은 diffuse 없음)
        vec3 diffuse = baseColor * (1.0 - metallic) / PI;
        radiance += diffuse * ndotl * frame.uLightColor.rgb * shadowFactor;

        // GGX specular
        float d = ggxD(ndoth, roughness);
        float g = ggxG(ndotv, roughness) * ggxG(ndotl, roughness);
        vec3 f = fresnelSchlick(vdoth, f0);

        vec3 specular = (d * g * f) / (4.0 * ndotv * ndotl + 1e-5);
        radiance += specular * ndotl * frame.uLightColor.rgb * shadowFactor;
    }

    // Ambient (상수, 항상 적용)
    radiance += baseColor * frame.uAmbient.rgb;
    radiance += evaluateIbl(fragWorldPos, fragWorldNormal, baseColor, metallic, roughness);

    // Tone mapping은 swapchain sRGB가 하드웨어 처리하므로 생략
    outColor = vec4(encodeOutputColor(radiance * postProcessGain), 1.0);
}
