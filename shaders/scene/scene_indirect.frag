#version 450

layout(set = 1, binding = 0) uniform sampler2D baseColorTextures[64];

layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) flat in float fragUseTexture;
layout(location = 3) in vec3 fragNormal;
layout(location = 4) in vec3 fragViewPos;
layout(location = 5) flat in float fragClipSpace;
layout(location = 6) in vec3 fragWorldPos;
layout(location = 7) in vec3 fragWorldNormal;
layout(location = 8) flat in float fragMetallic;
layout(location = 9) flat in float fragRoughness;
layout(location = 10) flat in uint fragTextureIndex;

layout(location = 0) out vec4 outColor;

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

layout(set = 2, binding = 0) uniform ShadowParams {
    mat4 uLightViewProjection;
    vec4 uShadowTexelSize;
    vec4 uBiasParams;
    vec4 uPcfParams;
}
shadow;

layout(set = 2, binding = 1) uniform sampler2DShadow uShadowMap;

layout(set = 3, binding = 0) uniform sampler2D uPostProcessGain;

// 5-D1: 환경 광원 계약이다. set 5는 IBLProbe가 소유한다.
layout(set = 5, binding = 0) uniform samplerCube uIrradianceMap;
layout(set = 5, binding = 1) uniform samplerCube uPrefilteredMap;
layout(set = 5, binding = 2) uniform sampler2D uBrdfLut;

const float PI = 3.14159265359;

const vec2 pcfOffsets[9] = vec2[](vec2(-1.0, -1.0), vec2(0.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 0.0), vec2(0.0, 0.0),
                                  vec2(1.0, 0.0), vec2(-1.0, 1.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

float sampleShadow(vec3 worldPos, vec3 worldNormal) {
    vec3 sampleWorldPos = worldPos + normalize(worldNormal) * shadow.uBiasParams.w;
    vec4 lightPos = shadow.uLightViewProjection * vec4(sampleWorldPos, 1.0);
    lightPos.xyz /= lightPos.w;

    vec2 shadowUV = lightPos.xy * 0.5 + 0.5;
    if (shadowUV.x < 0.0 || shadowUV.x > 1.0 || shadowUV.y < 0.0 || shadowUV.y > 1.0) {
        return 1.0;
    }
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

float ggxD(float ndoth, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    denom = max(denom, 1e-5);
    return a2 / (PI * denom * denom);
}

float ggxG(float ndotv, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float denom = ndotv * (1.0 - k) + k;
    return ndotv / max(denom, 1e-5);
}

vec3 fresnelSchlick(float cosTheta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(1.0 - cosTheta, 5.0);
}

vec3 encodeOutputColor(vec3 color) {
    return (frame.uAmbient.w > 0.5) ? color.bgr : color;
}

vec3 evaluateIbl(vec3 worldPos, vec3 worldNormal, vec3 baseColor, float metallic, float roughness) {
    vec3 N = normalize(worldNormal);
    vec3 V = normalize(frame.uCameraPosition.xyz - worldPos);
    vec3 R = reflect(-V, N);
    float ndotv = max(dot(N, V), 0.0);
    float maxLod = max(frame.uCameraPosition.w, 0.0); // ScenePass가 넘긴 IBL 최대 LOD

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
    vec3 baseColor = fragColor;
    if (fragUseTexture > 0.5) {
        baseColor *= texture(baseColorTextures[int(fragTextureIndex)], fragTexCoord).rgb;
    }

    if (fragClipSpace > 0.5) {
        outColor = vec4(encodeOutputColor(baseColor * postProcessGain), 1.0);
        return;
    }

    float metallic = fragMetallic;
    float roughness = max(fragRoughness, 0.04);

    vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    vec3 V = normalize(-fragViewPos);
    vec3 N = normalize(fragNormal);
    vec3 L = normalize(frame.uLightDirection.xyz);
    vec3 H = normalize(V + L);

    float ndotl = max(dot(N, L), 0.0);
    float ndotv = max(dot(N, V), 0.0);
    float ndoth = max(dot(N, H), 0.0);
    float vdoth = max(dot(V, H), 0.0);

    bool lightingEnabled = (frame.uLightColor.x + frame.uLightColor.y + frame.uLightColor.z) > 0.0;

    vec3 radiance = vec3(0.0);

    if (lightingEnabled) {
        float shadowFactor = 1.0;
        if (shadow.uPcfParams.z > 0.5) {
            shadowFactor = sampleShadow(fragWorldPos, fragWorldNormal);
        }

        vec3 diffuse = baseColor * (1.0 - metallic) / PI;
        radiance += diffuse * ndotl * frame.uLightColor.rgb * shadowFactor;

        float d = ggxD(ndoth, roughness);
        float g = ggxG(ndotv, roughness) * ggxG(ndotl, roughness);
        vec3 f = fresnelSchlick(vdoth, f0);

        vec3 specular = (d * g * f) / (4.0 * ndotv * ndotl + 1e-5);
        radiance += specular * ndotl * frame.uLightColor.rgb * shadowFactor;
    }

    radiance += baseColor * frame.uAmbient.rgb;
    radiance += evaluateIbl(fragWorldPos, fragWorldNormal, baseColor, metallic, roughness);

    outColor = vec4(encodeOutputColor(radiance * postProcessGain), 1.0);
}
