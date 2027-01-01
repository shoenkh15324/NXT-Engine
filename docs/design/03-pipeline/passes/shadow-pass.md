# ShadowPass 상세

이 문서는 방향광 그림자 맵을 만드는 `ShadowPass`가 어떤 행렬을 계산하고, 어떤 파이프라인으로 깊이를 기록하며, `ScenePass`가 그 맵을 어떻게 샘플링하는지 설명합니다.

그래프 연결은 [../render-graph.md](../render-graph.md), 씬 셰이더의 조명 계산은 [scene-pass.md](scene-pass.md)를 함께 보세요.

---

## 1. 역할과 자원

`ShadowPass`는 하나의 방향광에 대한 깊이 전용 그림자 맵을 소유합니다.
그림자 패스 자체는 색을 출력하지 않고, 빛 시점에서 가장 가까운 표면 깊이만 기록합니다.
그 뒤 `ScenePass`가 카메라 표면 위치를 같은 광원 공간으로 변환해 그 깊이와 비교함으로써 그림자 여부를 결정합니다.

| 항목 | 값 |
|---|---|
| 기본 해상도 | `2048 × 2048` (`--shadow-size 1024\|2048\|4096`) |
| 형식 | `D32SFloatS8Uint` (`kShadowMapFormat`) |
| image usage | `DepthStencilAttachment \| Sampled` |
| 밉 수 | 1 |
| 예상 메모리 | `size × size × 8`바이트 (2048²면 32MiB) |
| 비교 샘플러 | Nearest, Nearest, Nearest, ClampToEdge, compare op `LessOrEqual` |

깊이 형식으로 `D32SFloat`가 아니라 `D32SFloatS8Uint`를 쓰는 이유는 WSLg의 dzn 드라이버가 `D32SFloat` 부착물 clear에서 장치를 잃는 문제를 피하기 위해서입니다.
프레임 루프 깊이 버퍼와 같은 이유이며, 깊이 정밀도는 32비트를 유지합니다.

### 1.1 view 두 개

그림자 맵은 같은 image에 view 두 개를 만듭니다.

- **부착물용 `view()`**: 깊이+스텐실 aspect를 포함하고 렌더 패스 깊이 부착물로 씁니다.
- **샘플링용 `samplerView()`**: `Depth` aspect만 포함하고 비교 샘플러와 함께 set 2 binding 1에 묶습니다.

비교 샘플러로 읽는 view는 깊이 aspect만 가져야 하므로 둘을 분리합니다.

### 1.2 꺼져 있을 때

`--shadow off` 등으로 패스가 비활성화되면 `ShadowPass`는 그림자 맵·샘플러·파이프라인을 만들지 않습니다.
대신 `Renderer`가 1×1 fallback 깊이 이미지와 비교 샘플러를 만들어 `ScenePass`의 set 2 binding 1을 채웁니다.
이 fallback 이미지는 그림자 패스가 꺼진 첫 프레임에 한 번 `Undefined → ShaderReadOnlyOptimal`로 전이합니다.
`ShadowParams`의 `pcfParams.z`가 0이므로 셰이더는 실제 샘플링을 하지 않고 직접광을 그대로 사용합니다.

---

## 2. 그림자 행렬 계산 흐름

`Renderer::record()`는 그림자 패스가 활성일 때 매 프레임 다음을 계산합니다.

1. `sceneWorldBounds(world)`로 그림자 캐스터를 감싸는 World 공간 AABB 합집합을 구합니다.
2. `buildDirectionalShadowMatrix(bounds, lightDirectionWorld, shadowSize)`로 광원 직교 투영 행렬을 만듭니다.
3. 결과 `ShadowMatrix::viewProjection`을 그림자 패스 push constant와 `ScenePass`의 `ShadowParams`에 넣습니다.

```mermaid
flowchart TD
    A["World의 SceneProxy 목록"] --> B["World 공간 + castsShadow=true만 선택"]
    B --> C["AABB 합집합 sceneWorldBounds"]
    C --> D["빛 방향에서 본 8개 꼭짓점 투영"]
    D --> E["광원 공간 X/Y 범위와 텍셀 크기 스냅"]
    E --> F["직교 투영 near/far 계산"]
    F --> G["ShadowMatrix view·projection·viewProjection"]
    G --> H["ShadowPass push constant"]
    G --> I["ShadowParams.descriptor set 2"]
```

### 2.1 캐스터 경계

`sceneWorldBounds()`는 다음 오브젝트만 포함합니다.

- `object.space == ObjectSpace::World`
- `object.castsShadow == true`

Clip 공간 회귀 오브젝트는 제외하고, 바닥면처럼 그림자를 받기만 하는 오브젝트는 기본 데모에서 `castsShadow=false`로 두어 경계를 키우지 않습니다.
캐스터가 하나도 없으면 `std::nullopt`가 되고 행렬은 `valid=false`로 남습니다.
이때 그림자 패스는 clear만 하고 draw를 기록하지 않습니다.

### 2.2 광원 공간과 텍셀 스냅

빛 방향 `lightDirectionWorld`는 표면에서 광원으로 향하는 단위 벡터입니다.
그래서 광원이 보는 방향은 `-lightDirectionWorld`이고, `lookAt`의 forward로 사용합니다.
빛이 거의 수직일 때(`abs(lightDir.y) >= 0.99`)는 up 벡터를 X축으로 바꿔 `lookAt` 퇴화를 피합니다.

씬 AABB의 8개 꼭짓점을 광원 회전 행렬로 옮겨 광원 공간 X/Y/Z 최소·최대를 구합니다.
X/Y 범위는 `snapAxis()`로 다음처럼 스냅합니다.

1. `extent = max(max - min, 1e-3)`
2. 초기 텍셀 크기 `initialTexel = extent / shadowSize`
3. 스냅으로 씬이 잘리지 않도록 양쪽에 텍셀 1개씩 여유를 더해 `expandedExtent = extent + 2 * initialTexel`
4. 실제 텍셀 크기 `texel = expandedExtent / shadowSize`
5. 중심을 `texel` 격자에 맞춰 `floor(center / texel + 0.5) * texel`로 스냅

중심을 텍셀 격자에 맞추면 카메라나 오브젝트가 조금 움직일 때 그림자 가장자리가 텍셀 단위로 떨리는 현상을 줄일 수 있습니다.

### 2.3 near/far 계산

광원은 `eye = lightDir * distance`에 두고 원점을 바라봅니다.
`distance`는 광원 공간 최대 Z와 씬 반지름에서 정하고, depth padding은 `max(0.05, radius * 0.05)`를 씁니다.
near는 `distance - maxZ - padding`, far는 `distance - minZ + padding`이고 최소 두께 0.001을 보장합니다.
그래서 씬 AABB 전체가 광원 직교 절두체 안에 들어옵니다.

계산이 유효하지 않은 경우는 다음과 같습니다.

- `shadowSize == 0`
- 빛 방향 길이 제곱이 `1e-12` 이하
- AABB 최소값이 최대값보다 큰 퇴화 상자

이 경우 `ShadowMatrix::valid`가 false이고 그림자 패스는 clear만 합니다.

---

## 3. ShadowParams와 set 2

`ScenePass` 프래그먼트 셰이더가 그림자를 샘플링하려면 광원 행렬과 bias·PCF 설정이 필요합니다.
이 값은 set 2의 112바이트 `ShadowParams` uniform buffer로 전달합니다.

| 필드 | 바이트 | 내용 |
|---|---:|---|
| `lightViewProjection` | 64 | 월드→광원 clip 행렬 |
| `shadowTexelSize` | 16 | xy는 `1 / shadowSize`, zw는 예약 |
| `biasParams` | 16 | x=constant, y=slope, z=clamp, w=normal offset 스케일 |
| `pcfParams` | 16 | x=PCF 활성(0/1), y=샘플 수(9), z=그림자 활성(0/1), w=예약 |

bias 상수는 `shadow_params.hpp`에 모여 있습니다.

| 상수 | 값 | 쓰이는 곳 |
|---|---:|---|
| `kShadowDepthBiasConstantFactor` | 1.23 | 그림자 파이프라인 래스터라이저 depth bias |
| `kShadowDepthBiasSlopeFactor` | 1.75 | 그림자 파이프라인 래스터라이저 slope-scaled depth bias |
| `kShadowDepthBiasClamp` | 0.0 | depth bias 상한 없음 |
| `kShadowNormalOffsetScale` | 0.001 | 프래그먼트 셰이더 월드 위치 normal offset |

`Renderer`는 `kFrameUniformSlots`와 같은 16개 슬롯에 `ShadowParams` uniform buffer와 descriptor set을 미리 만듭니다.
생성 시 set layout과 pool을 만들고, 각 슬롯의 descriptor set에 uniform buffer와 그림자 맵 샘플러 binding을 한 번씩 기록합니다.
프레임마다 `frameIndex % 16` 슬롯의 상시 매핑 메모리에 `ShadowParams`를 memcpy합니다.
프레임 기록 중에 `updateUniformBuffer`나 `updateCombinedImageSampler`를 호출하지 않으므로 descriptor 갱신 수가 늘지 않습니다.

그림자가 꺼진 경우의 초기 `ShadowParams`는 다음처럼 둡니다.

- `lightViewProjection`: 모든 성분 0인 행렬 (기본 `Mat4`는 단위 행렬이므로 명시적으로 0 채움)
- `shadowTexelSize`: `1/1`, `1/1`
- `pcfParams.x`(PCF) = 0, `pcfParams.z`(그림자 활성) = 0

`pcfParams.z`가 0이면 `scene.frag`가 `sampleShadow()`를 호출하지 않습니다.

---

## 4. 그래프 선언과 실행

`ShadowPass::declare()`는 그래프에 `shadow` 패스를 추가합니다.

```text
읽기: 없음
쓰기: shadowMap — DepthWrite
```

그림자 맵은 `Renderer::buildGraph()`가 `importResource("shadowMap", shadowPass_.samplerView(), kShadowMapFormat, Sampled, Sampled)`로 가져옵니다.
시작 상태와 종료 상태가 모두 `Sampled`입니다.
그래프가 계산하는 배리어는 다음과 같습니다.

1. `shadow` 패스 앞: `Sampled → DepthWrite`가 계획되지만 목적이 `DepthWrite` 부착물 사용이므로 `execute()`가 기록하지 않고 render pass 시작이 전이를 맡습니다.
2. `scene` 패스 앞: `shadow`가 쓴 뒤 `ScenePass`가 `Sampled`로 읽으므로 `DepthWrite → Sampled` 배리어를 그래프가 기록합니다.
3. 마지막에 `ScenePass`가 이미 `Sampled`로 읽었고 종료 상태도 `Sampled`라 마무리 배리어는 생기지 않습니다.

`ShadowPass` 콜백은 실행할 때 GPU timestamp 구간 `shadowBegin`/`shadowEnd`를 기록하고 `record()`를 호출합니다.
이 타임스탬프로 벤치마크 리포트의 `shadowGpu` p50/p95를 계산합니다.
그림자 패스가 꺼져 있어도 timestamp 구간을 한 번 기록해 쿼리 상태를 맞춥니다.

`ShadowPass::record()`는 다음 렌더 패스를 엽니다.

- 색 부착물: 없음 (`colorFormat = Undefined`)
- 깊이 부착물: `view()` (`D32SFloatS8Uint`)
- 크기: `shadowSize × shadowSize`
- `clearDepth = 1.0`, `depthLoadOp = Clear`
- `storeDepth = true`
- `depthFinalLayout = DepthStencilAttachmentOptimal`

매 프레임 전체 맵을 clear한 뒤 캐스터를 다시 그립니다.

---

## 5. 그림자 파이프라인과 기록

### 5.1 파이프라인

그림자 파이프라인은 깊이 전용입니다.

| 상태 | 값 |
|---|---|
| 정점 입력 | binding 0, stride `kCpuVertexStride = 32`, location 0 position vec3만 사용 |
| push constant | vertex stage, 64바이트 `ShadowPushConstants { mat4 lightViewProjection }` |
| 래스터라이저 | 컬링 없음, front face counter-clockwise, depth bias 활성 |
| depth bias | constant 1.23, slope 1.75, clamp 0 |
| 깊이 | test on, write on, compare op `Less` |
| 블렌딩 | 없음 |
| 색 형식 | `Undefined` |
| 깊이 형식 | `D32SFloatS8Uint` |
| descriptor set | 없음 |

프래그먼트 셰이더 `shadow.frag`는 빈 `main()`입니다.
깊이만 기록하면 되므로 색 출력이나 텍스처 샘플링이 없습니다.

`ShadowPushConstants`는 `matrix.viewProjection * object.model`을 담아 각 오브젝트를 광원 clip 공간으로 보냅니다.
`shadow.vert`는 `uLightViewProjection * vec4(inPosition, 1.0)`로 `gl_Position`을 계산합니다.

### 5.2 기록 루프

`ShadowPass::record()`는 `World::objects()`를 처음부터 끝까지 돕니다.
다음 조건을 만족하는 오브젝트만 그립니다.

- `object.space == ObjectSpace::World`
- `object.castsShadow == true`
- `meshes_.find(object.mesh)`가 유효한 GPU 메시를 반환

메시가 바뀔 때만 정점 버퍼 binding 0과 인덱스 버퍼를 다시 묶습니다.
그리고 push constant를 갱신한 뒤 indexed 메시면 `drawIndexed(indexCount, 1, ...)`, 비인덱스 메시면 `draw(vertexCount, 1, ...)`를 기록합니다.
`ShadowPass`는 draw 수가 바뀔 때만 `shadow: draws=... size=...` INFO 로그를 남깁니다.

ShadowPass는 카메라 프러스텀 컬링 결과인 `DrawList`를 쓰지 않습니다.
그 이유는 씬 전체 AABB가 광원 직교 절두체 안에 있도록 행렬을 만들었기 때문입니다.
카메라 밖에 있어도 그림자를 드리우는 캐스터는 그려야 하므로 월드 전체에서 캐스터를 고릅니다.

### 5.3 현재 한계: per-object 기록

ShadowPass는 아직 인스턴스 경로를 사용하지 않습니다.
`BatchList`나 `InstanceUploader`를 쓰지 않고 유효한 메시 캐스터마다 draw를 하나씩 기록합니다.
그래서 10만 캐스터 장면에서는 ScenePass의 인스턴싱 이점이 그림자 패스에서 상쇄될 수 있습니다.
이 사실은 Phase 4 기준선과 Phase 5 인계 문서에도 병목으로 기록되어 있습니다.

또한 그림자 맵은 방향광 하나에 대해 한 장만 만들고, CSM(cascaded shadow map), 점광·스팟 그림자, 투명 캐스터 전용 처리는 없습니다.

---

## 6. ScenePass에서 그림자 샘플링

`scene.frag`는 직접광을 계산할 때 `sampleShadow(fragWorldPos, fragWorldNormal)`을 호출합니다.
그림자 패스가 꺼졌으면 `pcfParams.z`가 0이라 이 함수를 호출하지 않습니다.

### 6.1 normal offset과 광원 투영

```glsl
vec3 sampleWorldPos = worldPos + normalize(worldNormal) * shadow.uBiasParams.w;
vec4 lightPos = shadow.uLightViewProjection * vec4(sampleWorldPos, 1.0);
lightPos.xyz /= lightPos.w;
```

표면 위치를 표면 노멀 방향으로 0.001만큼 옮깁니다.
이 normal offset은 depth bias와 함께 그림자 acne(표면이 자기 그림자로 얼룩지는 현상)를 줄입니다.
그다음 월드 위치를 광원 clip 공간으로 옮기고 원근 나눗셈을 합니다.

### 6.2 UV·깊이 범위 검사

```glsl
vec2 shadowUV = lightPos.xy * 0.5 + 0.5;
if (shadowUV.x < 0.0 || shadowUV.x > 1.0 || shadowUV.y < 0.0 || shadowUV.y > 1.0) {
    return 1.0;
}
if (lightPos.z < 0.0 || lightPos.z > 1.0) {
    return 1.0;
}
```

그림자 맵 밖의 픽셀과 near/far 밖의 픽셀은 그림자가 아닌 "완전히 밝음"으로 처리합니다.
그래서 그림자 맵 경계에서 갑자기 어두워지는 노이즈를 줄입니다.

### 6.3 PCF

`pcfParams.x > 0.5`이면 3×3 커널의 9개 오프셋을 텍셀 크기만큼 옮겨 비교 샘플합니다.

```glsl
for (int i = 0; i < 9; ++i) {
    vec2 offsetUV = shadowUV + pcfOffsets[i] * texelSize;
    shadowSum += texture(uShadowMap, vec3(offsetUV, lightPos.z));
}
return shadowSum / 9.0;
```

비교 샘플러(`sampler2DShadow`, compare op `LessOrEqual`)는 참조 깊이보다 표면이 더 가까우면 1을, 가리면 0을 돌려줍니다.
따라서 평균값이 0~1 사이의 가시율이 되고, 이 값을 Lambert 확산과 GGX specular에 함께 곱합니다.
PCF를 끄면 한 번만 비교 샘플합니다.

depth bias 상수 자체는 그림자 패스 래스터라이저의 깊이 쓰기에서 적용되고, 프래그먼트 셰이더는 상수 값을 받기만 합니다.
그래서 `biasParams`의 x/y/z는 셰이더에서 직접 계산하지 않고 래스터라이저 설정과 같은 값을 유지합니다.

---

## 7. 설정과 측정

| 옵션 | 기본값 | 설명 |
|---|---|---|
| `--shadow on\|off` | on (Clip 월드는 자동 off) | 그림자 패스 자체를 켜고 끕니다. |
| `--shadow-size N` | 2048 | 1024/2048/4096만 허용합니다. |
| `--shadow-pcf on\|off` | on | 3×3 PCF를 켜고 끕니다. |

Clip 공간 회귀 월드(`--objects`)에서는 World 공간 캐스터가 없으므로 `--shadow`를 명시하지 않으면 자동으로 끄고, 명시적으로 `--shadow on`을 주면 옵션 검증에서 거부됩니다.

벤치마크 리포트의 관련 필드는 다음과 같습니다.

- `shadowResolution`: 그림자 맵 한 변 크기. 꺼져 있으면 0
- `shadowBytes`: `resolution² × 8`바이트 추정치. 꺼져 있으면 0
- `shadowGpu`: GPU timestamp로 잰 shadow 패스 구간. 꺼져 있거나 타임스탬프를 지원하지 않으면 `n/a`
- `graphPasses`: 그림자 on이면 shadow 패스를 포함합니다.

측정 결과와 bias·PCF 품질 기준은 [phase4-c4.md](../../../benchmarks/phase4/phase4-c4.md), 10만 캐스터 병목과 한계는 [phase4-baseline.md](../../../benchmarks/phase4/phase4-baseline.md)에 있습니다.

---

## 8. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/renderer/passes/shadow/shadow_pass.hpp`](../../../../src/nxt/renderer/passes/shadow/shadow_pass.hpp) | 그림자 패스 API, 형식·메모리 계산, 샘플러 설정 |
| [`src/nxt/renderer/passes/shadow/shadow_pass.cpp`](../../../../src/nxt/renderer/passes/shadow/shadow_pass.cpp) | 자원·파이프라인 생성, 깊이 기록, 그래프 선언 |
| [`src/nxt/renderer/shadow/shadow_matrix.cpp`](../../../../src/nxt/renderer/shadow/shadow_matrix.cpp) | 캐스터 경계와 방향광 직교 행렬·텍셀 스냅 계산 |
| [`src/nxt/renderer/shadow/shadow_params.hpp`](../../../../src/nxt/renderer/shadow/shadow_params.hpp) | bias 상수, `ShadowParams` 112바이트 배치, set 2 번호 |
| [`src/nxt/renderer/renderer.cpp`](../../../../src/nxt/renderer/renderer.cpp) | set 2 descriptor·fallback 생성, shadow pass 리소스 준비 |
| [`src/nxt/renderer/graph/renderer_graph.cpp`](../../../../src/nxt/renderer/graph/renderer_graph.cpp) | 프레임별 그림자 행렬 계산과 `ShadowParams` 복사 |
| [`shaders/shadow/shadow.vert`](../../../../shaders/shadow/shadow.vert) | 광원 행렬 push constant로 깊이 위치 계산 |
| [`shaders/scene/scene.frag`](../../../../shaders/scene/scene.frag) | normal offset, 범위 검사, 3×3 PCF, 조명에 그림자 곱 |
