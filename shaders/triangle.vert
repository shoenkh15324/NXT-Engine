#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;

layout(push_constant) uniform ObjectPushConstants {
    // World 공간은 Projection x View x Model, Clip 공간은 기존 transform이다.
    mat4 uMVP;
    vec4 color;
    // x: base color 텍스처를 샘플링할지 여부. 나머지는 예약이다.
    vec4 params;
}
object;

layout(location = 0) out vec3 fragColor;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) flat out float fragUseTexture;

void main() {
    gl_Position = object.uMVP * vec4(inPosition, 1.0);
    fragColor = object.color.rgb;
    fragTexCoord = inTexCoord;
    fragUseTexture = object.params.x;
}
