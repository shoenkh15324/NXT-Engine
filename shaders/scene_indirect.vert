#version 450
#extension GL_ARB_shader_draw_parameters : require

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;
layout(location = 2) in vec3 inNormal;

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 uView;
    mat4 uProjection;
    mat4 uViewProjection;
    vec4 uLightDirection;
    vec4 uLightColor;
    vec4 uCameraPosition;
    vec4 uAmbient;
} frame;

struct ObjectRecord {
    mat4 transform;
    vec4 baseColor;
    // x=metallic, y=roughness, z=worldSpace(1)/clip(0), w=useTexture
    vec4 params;
    // x=textureIndex, y=unused, z=unused, w=unused
    uvec4 indices;
    // x=kind, y=sourceIndex, z=visibleOrdinal, w=segmentIndex
    uvec4 meta;
};

layout(std430, set = 4, binding = 0) readonly buffer ObjectRecords {
    ObjectRecord records[];
} objectRecords;

layout(push_constant) uniform IndirectDrawConstants {
    uint recordBase;
} indirect;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) flat out float fragUseTexture;
layout(location = 3) out vec3 fragNormal;
layout(location = 4) out vec3 fragViewPos;
layout(location = 5) flat out float fragClipSpace;
layout(location = 6) out vec3 fragWorldPos;
layout(location = 7) out vec3 fragWorldNormal;
layout(location = 8) flat out float fragMetallic;
layout(location = 9) flat out float fragRoughness;
layout(location = 10) flat out uint fragTextureIndex;

void main() {
    ObjectRecord object = objectRecords.records[indirect.recordBase + uint(gl_DrawIDARB)];
    const bool worldSpace = object.params.z > 0.5;

    vec4 worldPos = object.transform * vec4(inPosition, 1.0);
    gl_Position = worldSpace ? (frame.uViewProjection * worldPos) : worldPos;

    fragColor = object.baseColor.rgb;
    fragTexCoord = inTexCoord;
    fragUseTexture = object.params.w;
    fragClipSpace = worldSpace ? 0.0 : 1.0;
    fragMetallic = object.params.x;
    fragRoughness = object.params.y;
    fragTextureIndex = object.indices.x;

    vec3 inputNormal = (dot(inNormal, inNormal) > 1e-8) ? inNormal : vec3(0.0, 0.0, 1.0);

    mat3 normalMatrix = transpose(inverse(mat3(object.transform)));
    vec3 worldNormal = normalMatrix * inputNormal;
    fragWorldNormal = (dot(worldNormal, worldNormal) > 1e-8) ? normalize(worldNormal) : vec3(0.0, 0.0, 1.0);

    fragWorldPos = worldPos.xyz / worldPos.w;

    mat3 viewNormalMatrix = transpose(inverse(mat3(frame.uView * object.transform)));
    vec3 viewNormal = viewNormalMatrix * inputNormal;
    fragNormal = (dot(viewNormal, viewNormal) > 1e-8) ? normalize(viewNormal) : vec3(0.0, 0.0, 1.0);

    vec4 viewPos = frame.uView * worldPos;
    fragViewPos = viewPos.xyz / viewPos.w;
}
