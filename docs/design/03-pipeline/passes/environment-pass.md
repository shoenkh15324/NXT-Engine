# EnvironmentPass 상세 (Sky·Grid)

`EnvironmentPass`는 하늘(`sky`: 절차적 하늘 또는 pre-filtered cubemap 스카이박스)과 기준면 그리드(`grid`)를 그리는 두 패스를 함께 소유합니다.
두 패스는 같은 클래스에 있지만 그래프에서는 별도 노드로 선언되고, 계산 방식·깊이 상태·블렌딩·자원 전달 방식이 서로 다릅니다.

그래프 연결은 [../render-graph.md](../render-graph.md), 환경 단축키 입력은 [../camera-and-input.md](../camera-and-input.md)를 보세요.

---

## 1. 공통 구조

`EnvironmentPass`는 다음을 소유합니다.

- 색 형식별 procedural sky 파이프라인 맵 (`skyPipelines_`)
- 색 형식별 cubemap sky 파이프라인 맵 (`skyCubemapPipelines_`, cubemap 셰이더·layout이 있을 때만 생성)
- 색 형식별 grid 파이프라인 맵 (`gridPipelines_`)
- grid용 uniform buffer·descriptor set 16슬롯 (`kGridUniformSlots = 16`)

두 셰이더 모두 정점 버퍼를 쓰지 않습니다.
`sky.vert`와 `grid.vert`가 `gl_VertexIndex`로 full-screen triangle 세 정점을 직접 만들어 `draw(3, 1, 0, 0)`으로 그립니다.
삼각형 좌표는 `(-1,-1)`, `(3,-1)`, `(-1,3)`이라 화면 전체를 덮습니다.

파이프라인은 Renderer 생성 시 swapchain 색 형식과 offscreen 회피 색 형식 두 가지에 대해 미리 만들어 둡니다.
프레임 기록 중에는 `target.colorFormat`으로 캐시에서 고르기만 합니다.

| 구분 | sky | grid |
|---|---|---|
| 정점 입력 | 없음 (fullscreen triangle) | 없음 (fullscreen triangle) |
| 깊이 테스트 | 꺼짐 | 켜짐, compare op `LessOrEqual` |
| 깊이 쓰기 | 꺼짐 | 꺼짐 |
| 블렌딩 | 꺼짐 | 켜짐 (alpha blend) |
| 데이터 전달 | push constant 128바이트 (cubemap 모드는 set 0 `samplerCube` 추가) | set 0 uniform buffer 208바이트 (16슬롯) |
| 그래프 읽기 | 없음 | `depth` — `DepthRead` |
| 그래프 쓰기 | `sceneTarget` — `ColorAttachment` | `sceneTarget` — `ColorAttachment` |

---

## 2. Sky 패스

### 2.1 그래프 선언과 렌더 패스

`declareSky()`는 `sky` 패스를 추가합니다.

```text
읽기: pre-filtered environment cubemap — Sampled (cubemap 스카이일 때만, 5-D3)
쓰기: sceneTarget — ColorAttachment
```

색 부착물은 `Clear`로 시작하고 깊이는 `DontCare`입니다.
sky는 화면 전체를 덮으므로 이전 색 내용을 이어받을 필요가 없습니다.
`colorFinalLayout`은 뒤에 ScenePass가 이어서 그릴 수 있도록 `ColorAttachmentOptimal`로 둡니다.

sky가 꺼져 있으면 sky 패스를 선언하지 않고, ScenePass가 색 부착물을 `Clear`로 시작합니다.
sky가 켜져 있으면 ScenePass는 `colorLoadOp = Load`로 sky 결과 위에 덧그립니다.

### 2.2 push constant

sky는 push constant `SkyPushConstants` 128바이트를 fragment stage로 보냅니다.

| 필드 | 바이트 | 내용 |
|---|---:|---|
| `inverseViewProjection` | 64 | `inverse(projection * view)` |
| `zenith` | 16 | 하늘 위쪽 색 |
| `horizon` | 16 | 지평선 색 |
| `ground` | 16 | 지평선 아래 색 |
| `cameraPos` | 16 | xyz는 월드 카메라 위치, w는 offscreen R/B 스왑 플래그 |

파이프라인 `pushConstantRange`는 fragment stage, offset 0, 크기 128바이트입니다.
절차적 하늘 파이프라인은 descriptor set을 사용하지 않습니다.
cubemap 하늘 파이프라인은 set 0 binding 0에 pre-filtered environment cubemap `samplerCube`를 둡니다 (5-D1).

### 2.3 방향 복원과 색 계산

`sky.frag`는 화면 좌표 `clipPos`에 대해 near와 far 점을 각각 역투영합니다.

```glsl
vec4 nearPoint = sky.inverseViewProjection * vec4(clipPos, 0.0, 1.0);
vec4 farPoint = sky.inverseViewProjection * vec4(clipPos, 1.0, 1.0);
vec3 dir = normalize((farPoint.xyz / farPoint.w) - (nearPoint.xyz / nearPoint.w));
```

직교 투영에서도 near/far 역투영이 평행 광선을 만들기 때문에 같은 코드가 원근·정사영 양쪽에서 동작합니다.

방향의 수직 성분 `h = dir.y`로 색을 정합니다.

- `h >= 0`: `mix(horizon, zenith, pow(clamp(h, 0, 1), 0.6))`
- `h < 0`: `mix(horizon, ground, clamp(-h * 4.0, 0, 1))`

5-D3부터 태양 디스크·산란광은 그리지 않습니다. 태양 하이라이트는 방향광 GGX 스페큘러만 담당하고, 배경과 환경 맵은 하늘·지면 환경광만 제공합니다. 구름 밝기도 태양 방향 의존 항을 뺀 고정값입니다.

그 위에 다음 효과를 더합니다.

- 수평선 위(`h > 0`)의 절차적 구름. 방향을 XZ 평면에 투영한 좌표로 4옥타브 value noise/fbm을 만들어 `smoothstep(0.55, 0.78, ...)` 구간을 하늘색과 섞습니다.
- 수평선 근처 헤이즈. `exp(-abs(h) * 9.0) * 0.65` 가중치로 지평선 색을 섞습니다.

출력은 `cameraPos.w > 0.5`일 때 `col.bgr`, 아니면 `col`입니다.
이 플래그는 offscreen RGBA에 그릴 때 채널 순서를 맞추기 위한 것입니다.

### 2.4 cubemap 스카이박스

`sky_cubemap.frag`는 `sky.vert`가 만든 fullscreen 삼각형과 같은 `SkyPushConstants`를 씁니다.
방향 복원도 procedural sky와 같은 역투영 공식을 쓰고, `textureLod(uEnvironmentMap, dir, 0.0).rgb`로
pre-filtered environment cubemap을 샘플링합니다. 출력은 procedural sky와 마찬가지로
`cameraPos.w > 0.5`일 때 `bgr`로 스왑합니다.

cubemap 파이프라인은 `skyCubemapFragmentShader`와 `skyCubemapLayout`이 모두 유효할 때만 생성됩니다.
`recordSky()`는 `FrameContext::environment.skybox == SkyboxMode::Cubemap`, 전달된 `skyCubemapSet`이
유효하고 해당 색 형식의 cubemap 파이프라인이 있을 때만 cubemap 경로를 쓰며, 아니면 절차적 하늘로
폴백합니다. cubemap 이미지·LUT·descriptor set은 `IBLProbe`가 Renderer 생성 시 한 번 만들고 픽셀 데이터는 첫 프레임 GPU IBL 패스가 기록합니다(5-D3). `sky` 패스는 pre-filtered 큐브맵을 `Sampled` 읽기로 선언해 생성 패스 뒤에 실행됩니다. `--ibl off`이면 cubemap set이 유효하지 않아 절차적 하늘로
폴백하고, 재질의 IBL 기여도 0이 됩니다.

---

## 3. Grid 패스

### 3.1 그래프 선언과 렌더 패스

`declareGrid()`는 `grid` 패스를 추가합니다.

```text
읽기: depth — DepthRead
쓰기: sceneTarget — ColorAttachment
```

이 읽기 의존성 때문에 `grid`는 ScenePass가 깊이를 쓴 뒤에 실행됩니다.
색과 깊이 부착물은 둘 다 `Load`로 이어받습니다.
ScenePass가 `storeDepth = gridOn`으로 깊이를 저장하기 때문에 grid가 씬 깊이를 검사할 수 있습니다.
grid가 꺼지면 ScenePass는 깊이를 저장하지 않고 grid 패스도 선언하지 않습니다.

grid의 `colorFinalLayout`은 멀티패스면 `ColorAttachmentOptimal`, 직접 그리기면 `PresentSrc`입니다.
grid도 깊이 쓰기는 끄므로 ScenePass 깊이 값을 바꾸지 않습니다.

### 3.2 grid uniform buffer

grid는 push constant 대신 set 0 binding 0의 uniform buffer를 씁니다.
크기는 `GridPushConstants` 208바이트이고 `kGridUniformSlots = 16`개 슬롯을 프레임 레인별로 씁니다.

| 필드 | 바이트 | 내용 |
|---|---:|---|
| `inverseViewProjection` | 64 | 광선 복원용 |
| `viewProjection` | 64 | 교점의 깊이 계산용 |
| `minor` | 16 | rgb=minor 선 색, w=offscreen R/B 스왑 플래그 |
| `major` | 16 | rgb=major 선 색, w=gridScale(미터) |
| `axisX` | 16 | rgb=X축 선 색 |
| `axisZ` | 16 | rgb=Z축 선 색 |
| `cameraPosition` | 16 | 카메라 위치 (현재 셰이더에서 직접 쓰지는 않음) |

슬롯마다 descriptor set은 생성 시 한 번만 기록하고, 프레임마다 상시 매핑 메모리에 내용을 memcpy한 뒤 `bindDescriptorSet(gridUniformSets_[slot], 0)`을 기록합니다.
grid 파이프라인의 descriptor set layout은 이 set 하나만 가집니다.

### 3.3 광선-평면 교점

`grid.frag`도 near/far를 역투영해 월드 공간 광선을 만듭니다.

```glsl
vec3 rayOrigin = nearPoint.xyz / nearPoint.w;
vec3 dir = normalize((farPoint.xyz / farPoint.w) - rayOrigin);
if (dir.y >= -1e-4) {
    discard;
}
float t = (0.02 - rayOrigin.y) / dir.y;
if (t <= 0.0) {
    discard;
}
vec3 hit = rayOrigin + dir * t;
```

평면 높이는 `Y = +0.02`입니다.
기본 데모 바닥면이 `Y = 0`에 있으므로 grid를 바닥보다 아주 살짝 위에 두어 z-fighting 없이 바닥 위에 보이게 합니다.
카메라가 수평선 위를 보거나 광선이 뒤쪽을 향하면 교점이 없으므로 discard합니다.

교점을 깊이로 변환해 `gl_FragDepth`에 씁니다.

```glsl
vec4 clip = grid.viewProjection * vec4(hit, 1.0);
gl_FragDepth = clamp(clip.z / clip.w, 0.0, 1.0);
```

깊이 테스트는 `LessOrEqual`, 깊이 쓰기는 꺼져 있습니다.
그래서 씬 오브젝트 뒤의 grid 픽셀은 깊이 테스트에서 탈락하고, 씬보다 카메라에 가까운 grid 픽셀만 보입니다.
깊이 쓰기를 끄면 grid가 다른 grid 픽셀의 깊이에 영향을 주지 않아 선이 겹쳐도 서로 가리지 않습니다.

### 3.4 선 그리기·LOD·페이드

교점의 XZ 좌표 `p = hit.xz`에서 선을 계산합니다.

- minor 칸 크기 `cell = max(grid.major.w, 1e-4)`
- major 칸 크기 `cell * 10`
- `gridLine(p, cell)`는 `p / cell`의 소수부 거리를 `fwidth`로 나누어 픽셀 단위 선 두께를 맞춥니다.
- minor 선은 alpha 0.45, major 선은 alpha 0.85로 major 선이 더 진합니다.
- `fwidth` 기반 LOD 페이드로 칸이 화면에서 너무 작아지면 멀리서 minor부터 사라지게 합니다.

축 선과 원점은 다음과 같습니다.

- X축은 `p.y`가 0에 가까운 줄, Z축은 `p.x`가 0에 가까운 줄이며 축 근처에서만 축 색을 섞습니다.
- 원점 마커는 `length(p)`가 `cell * 0.35 ~ cell * 0.5` 사이에서 0으로 사라지는 작은 원판입니다.
- 축 색은 프리셋과 무관하게 X축 빨강(`0.90, 0.30, 0.25`), Z축 파랑(`0.30, 0.55, 0.95`)입니다.

마지막으로 alpha를 두 단계로 줄입니다.

- 거리 페이드: `exp(-t * 0.02)`
- 지평선 페이드: `clamp(abs(dir.y) * 6.0, 0, 1)`

이 값으로 하늘 배경에 자연스럽게 녹아들게 합니다.
출력 rgb도 offscreen 채널 스왑 플래그(`minor.w > 0.5`)일 때 `bgr`로 바꿉니다.

### 3.5 블렌딩

grid 파이프라인은 `blendEnabled = true`입니다.
출력 알파가 0에 가까운 픽셀은 배경을 거의 바꾸지 않고, 선 부분만 원하는 알파로 덧그립니다.
깊이 테스트를 먼저 통과한 픽셀에만 블렌드하므로 씬 오브젝트 뒤의 선은 그려지지 않습니다.

---

## 4. 환경 프리셋

`environmentColorsFor(preset)`가 하늘 세 색과 grid minor/major 색을 돌려줍니다.
축 색 X/Z는 모든 프리셋에서 고정입니다.

| 프리셋 | zenith | horizon | ground | gridMinor | gridMajor |
|---|---|---|---|---|---|
| `dark` | (0.02, 0.03, 0.08) | (0.10, 0.13, 0.20) | (0.05, 0.06, 0.09) | (0.16, 0.20, 0.30) | (0.38, 0.46, 0.66) |
| `neutral` | (0.35, 0.42, 0.55) | (0.70, 0.75, 0.82) | (0.45, 0.47, 0.50) | (0.52, 0.56, 0.60) | (0.32, 0.36, 0.42) |
| `scientific` | (0.10, 0.30, 0.70) | (0.85, 0.90, 0.95) | (0.55, 0.58, 0.60) | (0.30, 0.55, 0.85) | (0.10, 0.35, 0.75) |

시작 프리셋은 `--env dark|neutral|scientific`으로 정하고 기본값은 `dark`입니다.
`--grid-scale`은 `gridScale`을 정하며 minor 칸 크기(미터)의 기본값은 1입니다.
major 칸은 항상 minor의 10배입니다.

실행 중에는 Engine이 입력을 받아 다음을 바꿉니다.

- `F1`: grid on/off
- `F2`: `features.ibl`이 켜져 있으면 skybox 모드 `procedural → cubemap → off` 순환, 꺼져 있으면 `procedural ↔ off` 토글
- `F3`: 프리셋 순환 (`Dark → Neutral → Scientific → Dark`)
- `Home`: 카메라를 기본 구도로 이동
- `R`: 카메라와 속도 배율 초기화

환경 상태는 매 프레임 `FrameContext::environment`로 Renderer에 전달됩니다.

---

## 5. 그래프 안에서의 배리어와 순서

기본 설정에서 환경 패스가 끼는 순서는 다음과 같습니다.

```text
shadow → sky → scene → grid → copy
```

각 경계에서 자원 상태는 다음처럼 바뀝니다.

1. `sky`: `sceneTarget`을 `Clear`로 쓰고 `ColorAttachmentOptimal`로 끝냅니다.
2. `scene`: `sceneTarget`을 `Load`로 이어받고 `depth`를 `DepthWrite`로 씁니다. `grid`가 켜져 있으면 `storeDepth = true`이고 색 최종 layout은 `ColorAttachmentOptimal`입니다.
3. `grid`: `depth`를 `DepthRead`로 읽기 시작하므로 그래프가 `DepthWrite → DepthRead` 배리어를 grid 앞에 기록합니다. 색은 `Load`로 이어받고 깊이 쓰기는 하지 않습니다.
4. `grid`의 색 최종 layout은 `copy`가 있으면 `ColorAttachmentOptimal`, 없으면 `PresentSrc`입니다.

`grid`가 꺼져 있고 `multipass`도 꺼져 있으면 ScenePass의 색 최종 layout이 바로 `PresentSrc`가 됩니다.
`sky`가 꺼져도 ScenePass가 `Clear`로 시작하므로 화면은 정상적으로 그려집니다.

---

## 6. 한계

- 하늘은 절차적 그라디언트·구름 노이즈와 pre-filtered environment cubemap 스카이박스를 지원합니다. 촬영형 HDR 파노라마 환경 맵과 동적 환경 캡처는 아직 없습니다.
- grid는 `Y = +0.02` 평면 하나만 그립니다. 지면 높이가 바뀌거나 바닥이 기울어지면 별도 처리가 필요합니다.
- grid는 depth를 쓰지 않으므로 반투명 오브젝트와의 정렬은 아직 다루지 않습니다.
- 환경광은 상수 ambient와 정적 환경 맵 IBL이 있습니다. 동적 환경 맵과 안개는 아직 없습니다.

---

## 7. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/renderer/passes/environment/environment_pass.hpp`](../../../../src/nxt/renderer/passes/environment/environment_pass.hpp) | 환경 색상표, push constant·uniform 배치, 공개 API |
| [`src/nxt/renderer/passes/environment/environment_pass.cpp`](../../../../src/nxt/renderer/passes/environment/environment_pass.cpp) | sky·grid 파이프라인 생성, 선언, 렌더 기록 |
| [`shaders/environment/sky.vert`](../../../../shaders/environment/sky.vert), [`shaders/environment/sky.frag`](../../../../shaders/environment/sky.frag) | fullscreen 삼각형, 역투영 방향, 하늘·구름 계산 |
| [`shaders/environment/sky_cubemap.frag`](../../../../shaders/environment/sky_cubemap.frag) | pre-filtered environment cubemap 스카이박스 샘플링 (5-D1) |
| [`shaders/ibl/ibl_irradiance.comp`](../../../../shaders/ibl/ibl_irradiance.comp), [`ibl_prefilter.comp`](../../../../shaders/ibl/ibl_prefilter.comp), [`ibl_brdf.comp`](../../../../shaders/ibl/ibl_brdf.comp) | GPU IBL 패스: irradiance·pre-filtered·BRDF LUT 적분 (5-D3) |
| [`shaders/environment/grid.vert`](../../../../shaders/environment/grid.vert), [`shaders/environment/grid.frag`](../../../../shaders/environment/grid.frag) | 광선-평면 교점, 선·축·원점·페이드 계산 |
| [`src/nxt/renderer/ibl/ibl_probe.hpp`](../../../../src/nxt/renderer/ibl/ibl_probe.hpp), [`ibl_probe.cpp`](../../../../src/nxt/renderer/ibl/ibl_probe.cpp) | persistent IBL 큐브맵·BRDF LUT 자원, cubemap 스카이 descriptor set, GPU IBL 생성 파이프라인 소유 (5-D1, 5-D3) |
| [`src/nxt/renderer/graph/renderer_graph.cpp`](../../../../src/nxt/renderer/graph/renderer_graph.cpp) | sky/grid 패스 선언, 부착물 Load/Clear·최종 layout 선택 |
| [`src/nxt/engine/engine_input.cpp`](../../../../src/nxt/engine/engine_input.cpp) | F1/F2/F3/Home/R 입력과 `EnvironmentSettings` 갱신 |
