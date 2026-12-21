#version 450

layout(set = 0, binding = 0) uniform GridUniform {
    mat4 inverseViewProjection;
    mat4 viewProjection;
    layout(offset = 128) vec4 minor;
    vec4 major;
    vec4 axisX;
    vec4 axisZ;
    vec4 cameraPosition;
}
grid;

layout(location = 0) in vec2 clipPos;
layout(location = 0) out vec4 outColor;

// 좌표 p를 칸 크기 cell로 나눈 값에서 선의 세기를 구한다.
// fwidth로 화면 픽셀 단위 두께를 재므로 멀리서도 선이 일정하게 보인다.
float gridLine(float p, float cell) {
    float g = p / cell;
    float w = max(fwidth(g), 1e-5);
    float a = abs(fract(g - 0.5) - 0.5) / w;
    return 1.0 - min(a, 1.0);
}

void main() {
    // near와 far를 각각 역투영해 광선을 만든다. 직교 투영에서도 평행 광선이 된다.
    vec4 nearPoint = grid.inverseViewProjection * vec4(clipPos, 0.0, 1.0);
    vec4 farPoint = grid.inverseViewProjection * vec4(clipPos, 1.0, 1.0);
    vec3 rayOrigin = nearPoint.xyz / nearPoint.w;
    vec3 dir = normalize((farPoint.xyz / farPoint.w) - rayOrigin);

    // 수평선 위쪽은 평면과 만나지 않는다.
    if (dir.y >= -1e-4) {
        discard;
    }

    // 카메라 광선과 XZ 평면(Y=-0.02)의 교점이다. 평면을 메시보다 살짝 아래에 둔다.
    float t = (-0.02 - rayOrigin.y) / dir.y;
    if (t <= 0.0) {
        discard;
    }
    vec3 hit = rayOrigin + dir * t;

    // 오브젝트 뒤에 있는 그리드는 그리지 않는다.
    vec4 clip = grid.viewProjection * vec4(hit, 1.0);
    gl_FragDepth = clamp(clip.z / clip.w, 0.0, 1.0);

    const float cell = max(grid.major.w, 1e-4);
    const vec2 p = hit.xz;

    // LOD: 칸이 화면에서 너무 작아지면 minor부터 걷어 멀리서 뭉개짐을 막는다.
    const float minorFade = clamp(1.5 - fwidth(p.x / cell) * 2.0, 0.0, 1.0) *
                            clamp(1.5 - fwidth(p.y / cell) * 2.0, 0.0, 1.0);
    const float majorFade = clamp(1.5 - fwidth(p.x / (cell * 10.0)) * 2.0, 0.0, 1.0) *
                            clamp(1.5 - fwidth(p.y / (cell * 10.0)) * 2.0, 0.0, 1.0);

    const float minorLine = max(gridLine(p.x, cell), gridLine(p.y, cell));
    const float majorLine = max(gridLine(p.x, cell * 10.0), gridLine(p.y, cell * 10.0));
    // X축은 worldZ=0인 줄, Z축은 worldX=0인 줄이다. 축 색은 축 근처에서만 쓴다.
    const float axisXLine = gridLine(p.y, cell) * (1.0 - smoothstep(cell * 0.25, cell * 0.75, abs(p.y)));
    const float axisZLine = gridLine(p.x, cell) * (1.0 - smoothstep(cell * 0.25, cell * 0.75, abs(p.x)));

    vec3 color = grid.minor.rgb;
    float alpha = minorLine * 0.45 * minorFade;
    color = mix(color, grid.major.rgb, majorLine);
    alpha = max(alpha, majorLine * 0.85 * majorFade);
    color = mix(color, grid.axisX.rgb, axisXLine);
    alpha = max(alpha, axisXLine * majorFade);
    color = mix(color, grid.axisZ.rgb, axisZLine);
    alpha = max(alpha, axisZLine * majorFade);

    // 원점 마커는 축색을 섞어 밝힌 작은 원판이다.
    const float origin = 1.0 - smoothstep(cell * 0.35, cell * 0.5, length(p));
    color = mix(color, clamp(mix(grid.axisX.rgb, grid.axisZ.rgb, 0.5) * 1.35, 0.0, 1.0), origin);
    alpha = max(alpha, origin * majorFade);

    // 거리 페이드와 지평선 페이드로 하늘 배경에 녹인다.
    alpha *= exp(-t * 0.02);
    alpha *= clamp(abs(dir.y) * 6.0, 0.0, 1.0);

    outColor = vec4((grid.minor.w > 0.5) ? color.bgr : color, alpha);
}
