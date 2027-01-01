#version 450

// 6-B2: 카메라 광선을 정적 볼륨 텍스처의 월드 박스 구간으로 보행하며 색과
// 불투명도를 누적한다.
// 6-B3: 전송 함수(tf)는 밀도를 색인하는 2D LUT다. 가로축이 밀도 [0,1]이고
// 세로 행이 프리셋(texel·blue-red·blackbody·grayscale)이다. 행을 push constant로
// 골라 실행 중 즉시 외관을 바꾼다.
layout(set = 0, binding = 0) uniform sampler3D uVolume;
layout(set = 0, binding = 1) uniform sampler2D uTransfer;

// volumetric_ray_march_pass.hpp의 RayMarchPushConstants와 같은 배치이다 (128바이트).
layout(push_constant) uniform RayMarchPush {
    mat4 inverseViewProjection; // 근평면/원평면 역투영으로 픽셀 광선을 만든다.
    vec4 volumeMin;             // xyz=박스 최소 월드 좌표, w=LUT 색인 앞 밀도 배율
    vec4 volumeMax;             // xyz=박스 최대 월드 좌표, w=LUT 알파 뒤 불투명도 배율
    vec4 march;                 // x=화면 폭, y=화면 높이, z=스텝 수, w=0(예약)
    vec4 transfer;              // x=LUT 행(프리셋), y=텍셀 색 모드(1=텍스처 GBA, 0=LUT)
}
pc;

layout(location = 0) out vec4 outColor;

// 근평면 점과 원평면 점을 역투영해 이 픽셀의 월드 광선을 만든다. 원근·정사영
// 투영 모두에서 성립한다(grid.frag와 같은 규약). direction은 정규화하지 않아
// t=1이 원평면이 되고, 박스 교차·보행이 같은 매개변수를 공유한다.
void rayFromPixel(vec2 clipPos, out vec3 origin, out vec3 direction) {
    vec4 nearPoint = pc.inverseViewProjection * vec4(clipPos, 0.0, 1.0);
    vec4 farPoint = pc.inverseViewProjection * vec4(clipPos, 1.0, 1.0);
    origin = nearPoint.xyz / nearPoint.w;
    direction = (farPoint.xyz / farPoint.w) - origin;
}

// 광선 성분의 역수를 구한다. 0에 가까운 성분은 부호를 유지한 큰 값으로 대체해
// 박스와 평행한 축이 교차 판정을 망가뜨리지 않게 한다. 박스 밖의 평행 광선은
// 대체값의 부호 때문에 자연스럽게 교차 실패가 된다.
vec3 inverseDirection(vec3 direction) {
    vec3 inv = vec3(1.0) / direction;
    if (abs(direction.x) < 1.0e-8) {
        inv.x = (direction.x >= 0.0) ? 1.0e8 : -1.0e8;
    }
    if (abs(direction.y) < 1.0e-8) {
        inv.y = (direction.y >= 0.0) ? 1.0e8 : -1.0e8;
    }
    if (abs(direction.z) < 1.0e-8) {
        inv.z = (direction.z >= 0.0) ? 1.0e8 : -1.0e8;
    }
    return inv;
}

// 슬랩 교차로 광선과 박스의 [tEnter, tExit] 구간을 구한다. 교차하지 않거나
// 박스가 근평면 뒤에만 있으면 false다.
bool intersectBox(vec3 origin, vec3 direction, out float tEnter, out float tExit) {
    const vec3 invDir = inverseDirection(direction);
    const vec3 t0 = (pc.volumeMin.xyz - origin) * invDir;
    const vec3 t1 = (pc.volumeMax.xyz - origin) * invDir;
    const vec3 tMin = min(t0, t1);
    const vec3 tMax = max(t0, t1);
    tEnter = max(max(tMin.x, tMin.y), tMin.z);
    tExit = min(min(tMax.x, tMax.y), tMax.z);
    return tExit > max(tEnter, 0.0);
}

void main() {
    // gl_FragCoord로 fullscreen UV를 만들고 NDC로 되돌린다(tonemap.frag 패턴).
    // sky.vert가 넘기는 clipPos와 같은 값이다.
    const vec2 uv = gl_FragCoord.xy / max(pc.march.xy, vec2(1.0));
    const vec2 clipPos = uv * 2.0 - 1.0;

    vec3 origin;
    vec3 direction;
    rayFromPixel(clipPos, origin, direction);

    float tEnter;
    float tExit;
    if (!intersectBox(origin, direction, tEnter, tExit)) {
        outColor = vec4(0.0);
        return;
    }

    // 박스 안쪽 구간만 보행한다. t는 0=근평면, 1=원평면 매개변수이다.
    const float start = max(tEnter, 0.0);
    const int steps = int(pc.march.z);
    const float dt = (tExit - start) / max(float(steps), 1.0);

    // 앞→뒤 합성: 앞 샘플이 뒤 샘플을 가린다. 조기 종료는 투과율이 1% 아래로
    // 떨어지면 뒤 구간이 화면에 거의 기여하지 않는다는 근거로 루프를 끊는다.
    vec3 colorSum = vec3(0.0);
    float transmittance = 1.0;
    for (int i = 0; i < steps; ++i) {
        if (transmittance <= 0.01) {
            break;
        }
        const vec3 world = origin + direction * (start + (float(i) + 0.5) * dt);
        // 월드 박스 좌표를 정규화 볼륨 좌표로 바꾼다(6-B1 계약: [-1,1]³ → [0,1]³).
        // 면 근처의 반올림 오차는 ClampToEdge 샘플러가 흡수한다.
        const vec3 uvw = (world - pc.volumeMin.xyz) / (pc.volumeMax.xyz - pc.volumeMin.xyz);
        const vec4 texel = texture(uVolume, uvw);
        // 전송 함수: 밀도(R)를 정규화해 LUT 색인으로 쓴다. LUT는 256×4 아틀라스로
        // 가로가 밀도 [0,1], 세로 행이 프리셋이다. 행 v는 (행+0.5)/4 — 4행 아틀라스의
        // 정확한 텍셀 중심이라 세로 보간이 일어나지 않는다(프리셋 수는 계약 상수).
        const float t = clamp(texel.r * pc.volumeMin.w, 0.0, 1.0);
        const vec4 tf = texture(uTransfer, vec2(t, (pc.transfer.x + 0.5) * 0.25));
        // 텍셀 프리셋은 색만 볼륨 텍스처 GBA에서 가져온다. 알파는 모든 프리셋이
        // LUT ramp × 불투명도 배율로 통일한다.
        const vec3 albedo = (pc.transfer.y > 0.5) ? max(texel.gba, vec3(0.0)) : max(tf.rgb, vec3(0.0));
        const float alpha = clamp(tf.a * pc.volumeMax.w, 0.0, 1.0);
        colorSum += (transmittance * alpha) * albedo;
        transmittance *= (1.0 - alpha);
    }

    // 파이프라인 블렌드는 src=SrcAlpha·dst=OneMinusSrcAlpha 표준 합성이므로
    // 곧은(비-프리멀티플라이드) 색을 내야 한다. 알파 가중 합을 알파로 나눠
    // 평균 색을 만든다. 광선이 박스를 비켜가면 알파 0으로 배경을 그대로 둔다.
    const float alphaOut = 1.0 - transmittance;
    outColor = vec4(colorSum / max(alphaOut, 1.0e-4), alphaOut);
}
