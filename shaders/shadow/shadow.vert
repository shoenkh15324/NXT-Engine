#version 450

layout(location = 0) in vec3 inPosition;

layout(push_constant) uniform ShadowPushConstants {
    mat4 uLightViewProjection;
} shadow;

void main() {
    gl_Position = shadow.uLightViewProjection * vec4(inPosition, 1.0);
}
