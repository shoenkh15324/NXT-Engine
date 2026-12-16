#version 450

// set 1, binding 0은 renderer의 base color 텍스처이다 (texture_sampler.hpp와 같다).
layout(set = 1, binding = 0) uniform sampler2D baseColorTexture;

layout(location = 0) in vec3 fragColor;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) flat in float fragUseTexture;
layout(location = 3) in vec3 fragNormal;

layout(location = 0) out vec4 outColor;

void main() {
    vec4 base = vec4(fragColor, 1.0);
    if (fragUseTexture > 0.5) {
        // sRGB image를 읽으므로 Vulkan이 자동으로 선형화한다. UV는 뒤집지 않는다.
        base *= texture(baseColorTexture, fragTexCoord);
    }
    outColor = base;
}
