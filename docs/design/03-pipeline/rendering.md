# 컬링과 그리기 시퀀스

이 문서는 한 프레임에서 월드의 오브젝트가 어떻게 걸러지고, 배치되고, 여러 렌더 패스를 거쳐 화면에 그려지는지 설명합니다.
Phase 5까지 반영한 현재 구현을 기준으로 하며, 용어가 낯설면 [용어 사전](../00-glossary.md)과 [NXT Engine 아키텍처](../01-overview/architecture.md)를 먼저 보세요.

이 문서는 전체 흐름을 잇는 허브 역할을 합니다.
각 주제의 내부 동작은 아래 상세 문서에서 깊게 다룹니다.

| 주제 | 상세 문서 |
|---|---|
| 패스 선언·컴파일·배리어·transient 풀 | [render-graph.md](render-graph.md) |
| 배칭·인스턴스 업로드·인스턴스 경로 | [batching-instancing.md](batching-instancing.md) |
| ScenePass의 descriptor·파이프라인·일반/인스턴스 경로·셰이더 | [passes/scene-pass.md](passes/scene-pass.md) |
| ShadowPass의 행렬·그림자 맵·bias·PCF | [passes/shadow-pass.md](passes/shadow-pass.md) |
| sky·grid 계산과 환경 설정 | [passes/environment-pass.md](passes/environment-pass.md) |
| 멀티패스·CopyPass·채널 스왑·배리어 | [passes/copy-pass.md](passes/copy-pass.md) |

---

## 1. 큰 흐름

한 프레임의 렌더링은 다음 순서로 진행됩니다.

```mermaid
sequenceDiagram
    autonumber
    participant FL as FrameLoop
    participant EF as Engine::recordFrame
    participant R as Renderer
    participant BL as BatchList
    participant IU as InstanceUploader
    participant G as RenderGraph
    participant SP as ScenePass
    participant EP as EnvironmentPass
    participant SHP as ShadowPass

    FL->>EF: recordFrame(encoder, FrameTarget)
    EF->EF: 카메라 view/projection/frustum 계산
    EF->>R: cull(world, frustum, cullingEnabled, drawList)
    R-->>EF: DrawList
    
    opt features.instancing
        EF->>BL: buildBatches(drawList, batchList)
    end
    
    EF->EF: 방향광·FrameContext 구성
    EF->>R: record(encoder, FrameContext, world)
    R->>IU: batchList가 있으면 인스턴스 배열 upload 또는 clearFrame
    R->>R: shadow 행렬·그림자 파라미터, compute/IBL/간접 경로 준비
    R->>G: compute·IBL 생성·shadow·sky·scene·grid·후처리/copy 패스 선언
    R->>G: compile()
    G-->>R: 패스 순서, 배리어 계획, transient 수명
    
    alt 컴파일 성공
        R->>G: execute(encoder, context, compiled, transientPool)
        G->>G: compute 패스와 첫 프레임 GPU IBL 생성 패스 기록
        G->>SHP: shadow 패스가 켜져 있으면 그림자 맵 기록
        G->>EP: sky가 켜져 있으면 하늘 Clear 또는 cubemap 기록
        G->>SP: ScenePass 기록 - 경로 우선순위에 따라 GPU cull/multi indirect/indirect/multidraw/instanced/per-object
        G->>EP: grid가 켜져 있으면 기준면 기록
        G->>G: 후처리 on이면 bloom extract/blur/tonemap, off이면 multipass CopyPass
        G-->>R: 그래프 실행 완료
    else 컴파일 실패
        R->>R: 오류 로그
        R->>SP: ScenePass 직접 기록 fallback
    end
    
    R->>R: GraphStats 갱신
    R-->>EF: 이번 프레임 씬 draw 수
    EF-->>FL: draw 수
    FL->>FL: submit -> present
```

`Renderer::record`가 돌려주는 draw 수는 **ScenePass가 기록한 씬 draw 수**입니다.
`ShadowPass`, sky, grid, `CopyPass`의 draw는 이 값에 포함하지 않고 필요하면 별도 통계나 로그로 봅니다.
인스턴싱이 켜져 있으면 씬 draw 수는 배치 수와 같아야 합니다.

---

## 2. 컬링과 DrawList

컬링은 화면에 보이지 않는 오브젝트를 먼저 걸러내는 작업입니다.

- `Renderer::cull()`은 `World`의 `SceneProxy` 목록을 worker 스레드와 병렬로 검사합니다.
- 각 worker는 자기 청크만 훑어 `DrawListChunk`에 결과를 씁니다.
- 모든 청크가 끝나면 청크 순서대로 `DrawList`에 합칩니다.
- 그래서 `DrawList`의 순서는 항상 월드 순서와 같고, 같은 입력이면 draw 순서도 같습니다.
- 컬링이 꺼져 있으면 교차 검사 없이 모든 오브젝트를 담습니다.

World 공간 오브젝트는 카메라 프러스텀과 경계 상자를 비교하고, Clip 공간 오브젝트는 clip 공간 프러스텀과 비교합니다.
`--objects 100000` 모드는 Clip 공간 회귀 모드라서 3D 카메라 행렬이 적용되지 않습니다.

---

## 3. 배칭과 인스턴스 업로드

`features.instancing`이 켜져 있으면 컬링 뒤에 `buildBatches(drawList, batchList)`가 실행됩니다.

### 3.1 배치 만들기

`BatchList`는 visible 목록을 두 번 훑습니다.

1. 첫 번째 훑기에서 첫 등장 순서로 배치를 만들고, 오브젝트가 어느 배치에 속하는지 기록합니다.
2. 두 번째 훑기에서 각 배치의 인스턴스 배열을 연속으로 채웁니다.

배치 키는 **메시 + base color 텍스처 + metallic + roughness + 공간 + 파이프라인 종류**입니다.
색은 배치 키에 넣지 않고 `InstanceData`의 `color`로 저장하므로, 색만 다른 오브젝트는 한 배치에 묶입니다.
`InstanceData`는 변환 행렬 64바이트와 색 16바이트, 모두 80바이트입니다.

### 3.2 인스턴스 업로드

`Renderer::record`는 `FrameContext::batchList`가 있으면 `InstanceUploader`로 이번 프레임 인스턴스 배열을 올립니다.

- `frameIndex`에 해당하는 슬롯을 고릅니다.
- 슬롯 버퍼는 미리 매핑되어 있으므로 `memcpy`만 합니다.
- capacity가 부족하면 2의 거듭제곱으로 키워 다시 만들고, 그렇지 않으면 기존 버퍼를 씁니다.
- 업로드 결과는 `InstanceUploadView`로 `ScenePass`에 넘깁니다.

`InstanceUploadView`에는 버퍼 핸들, 시작 오프셋, stride, 인스턴스 수가 들어 있습니다.
이 뷰가 유효하지 않거나 배치 목록이 비어 있으면 `ScenePass`는 일반 경로로 폴백합니다.
배치 키의 정확한 비교 규칙, 16슬롯 ring과 capacity 증가, 선택 조건은 [batching-instancing.md](batching-instancing.md)에서 자세히 다룹니다.

---

## 4. 그림자 패스

`shadow`가 켜져 있으면 `Renderer`는 그래프에 `ShadowPass`를 먼저 선언합니다.

1. `sceneWorldBounds(world)`로 그림자 캐스터를 감싸는 World 공간 경계 상자를 구합니다.
2. 방향광 방향과 경계 상자로 직교 투영 광원 행렬 `ShadowMatrix`를 만듭니다.
3. 그림자 맵을 `DepthWrite`로 쓰는 패스로 선언하고, `ShadowPass::record()`가 World 공간 메시 캐스터를 깊이 전용 파이프라인으로 그립니다.
4. `castsShadow=false`인 오브젝트는 그리지 않고 경계 계산에서도 제외합니다.

그림자 맵은 persistent 자원입니다.
그래프는 그림자 맵을 처음에는 `Sampled`, 패스에서는 `DepthWrite`, 씬 패스에서는 `Sampled`로 전이하도록 배리어를 계획합니다.
`shadow`가 꺼져 있으면 그림자 맵 패스를 선언하지 않고, `ScenePass`는 1x1 fallback 깊이 이미지를 사용해 layout을 유지합니다.

그림자 패스는 아직 인스턴스 경로를 쓰지 않습니다.
그래서 10만 캐스터 장면에서는 그림자 패스가 오브젝트마다 draw를 기록하는 병목으로 남아 있습니다.
텍셀 스냅·near/far 계산, ShadowParams와 set 2, normal offset·3×3 PCF 계산은 [passes/shadow-pass.md](passes/shadow-pass.md)에 정리되어 있습니다.

---

## 5. 하늘과 그리드

### 5.1 하늘 패스

`skybox` 모드가 `Off`가 아니면 씬보다 먼저 sky 패스를 실행합니다.

- 색 부착물은 `Clear`로 시작하고, 깊이는 `DontCare`입니다.
- fullscreen triangle을 그리고, inverse view-projection으로 화면 방향을 월드 방향으로 되돌려 하늘 그라디언트를 칠하거나 pre-filtered environment cubemap을 샘플링합니다 (`--skybox procedural|cubemap|off`).
- 깊이 테스트와 깊이 쓰기는 끕니다.

### 5.2 씬 패스

`ScenePass`는 하늘이 그린 색을 `Load`로 이어받고, 깊이를 쓰면서 오브젝트를 그립니다.
색 부착물의 최종 layout은 grid나 multipass 여부에 따라 정해집니다.
`storeDepth`는 grid가 켜져 있을 때만 true입니다.
재질 셰이더는 set 5의 IBL 환경 샘플러와 `FrameUniforms::cameraPosition`으로 정적 환경 맵의 확산광·시점 의존 반사를 계산합니다 (`--ibl on|off`).

### 5.3 그리드 패스

`grid`가 켜져 있으면 씬 뒤에 grid 패스를 실행합니다.

- 색과 깊이를 모두 `Load`로 이어받습니다.
- 그리드 셰이더는 카메라 광선과 `Y=+0.02`의 XZ 평면 교점을 계산해 선을 그립니다.
- 깊이 테스트는 `LessOrEqual`, 깊이 쓰기는 끄고, 알파 블렌딩을 켭니다.
- 그래서 씬 오브젝트 뒤의 그리드는 가려지고, 바닥 위의 그리드는 보입니다.

기본 데모의 바닥면은 `Y=0`에 있고 그리드는 그보다 살짝 위에 있습니다.
바닥면은 `castsShadow=false`라서 그림자 맵 경계를 키우지 않습니다.
sky의 역투영·구름·헤이즈, grid의 교점·깊이·LOD·페이드·프리셋은 [passes/environment-pass.md](passes/environment-pass.md)에서 자세히 설명합니다.

---

## 6. ScenePass의 그리기 경로

`ScenePass`는 다음 우선순위로 경로를 선택합니다.
자세한 선택 조건과 descriptor·셰이더 계산은 [passes/scene-pass.md](passes/scene-pass.md)에 있습니다.

1. GPU 작성 다중 간접 구간이 준비되면 `recordMultiIndirect` (5-C5)
2. GPU 컬링 결과가 준비되면 `recordGpuCull` (5-C4)
3. CPU 간접 인수가 준비되면 간접 `recordPerObject` (5-B2)
4. `multiDraw`가 켜져 있으면 `recordMultiDraw` (5-A3)
5. 인스턴스 배치·업로드가 유효하면 `recordInstanced` (4-D3)
6. 그 외에는 일반 `recordPerObject`로 폴백

GPU 컬링·다중 간접·간접·다중 드로우 경로는 모두 기본값 `off`인 opt-in이며, 장치 기능이나 준비 상태가 맞지 않으면 다음 경로로 내려갑니다.

### 6.1 일반 경로

일반 경로는 `DrawList`의 SceneProxy를 순서대로 돌면서 draw를 기록합니다.

- 메시가 있으면 indexed 파이프라인, 없으면 단위 삼각형 파이프라인을 고릅니다.
- 오브젝트의 모델 행렬·색·metallic·roughness·공간을 push constant로 넘깁니다.
- base color 텍스처가 있으면 set 1에 bind하고, 없으면 fallback 흰색 텍스처를 bind하며 `useTexture=0`으로 보냅니다.
- set 0·2·3·5(프레임 공통·그림자·후처리 gain·IBL 환경)는 파이프라인을 바꿀 때 한 번 bind합니다.
- 인덱스 메시는 `drawIndexed`, 비인덱스 메시는 `draw`, 메시 없는 오브젝트는 `draw(3)`을 기록합니다.

### 6.2 인스턴스 경로

`batchList`와 인스턴스 업로드 뷰가 유효하고, 업로드한 인스턴스 수가 배치 목록과 같으며, 배치가 비어 있지 않으면 인스턴스 경로를 선택합니다.

- 배치마다 파이프라인을 고릅니다. 메시가 있는 배치는 인스턴스 인덱스 파이프라인, 없는 배치는 인스턴스 단위 삼각형 파이프라인입니다.
- 정점 버퍼 binding 0에 메시 또는 단위 삼각형 버퍼를 묶습니다.
- 인스턴스 버퍼 binding 1에 `InstanceUploadView`의 버퍼를 한 번 묶습니다.
- 배치의 texture로 set 1을 바꾸고, metallic·roughness·공간은 push constant `params`로 넘깁니다.
- draw에는 배치의 `instanceCount`와 `firstInstance`를 넘깁니다. GPU는 `firstInstance + i`번째 인스턴스 데이터로 변환과 색을 읽습니다.

인스턴스 경로의 셰이더 입력은 location 3~6에 변환 행렬의 네 열, location 7에 색이 연결됩니다.
이 입력은 `scene_instanced.vert`가 받고, 프래그먼트 계산은 일반 경로와 같은 `scene.frag`를 공유합니다.
set 0~3·5 배치(다중 간접은 set 4 포함), 80/96바이트 push constant, 파이프라인 캐시, SPIR-V 계약 검증, IBL·조명·그림자 셰이더 계산은 [passes/scene-pass.md](passes/scene-pass.md)에서 더 깊게 다룹니다.

---

## 7. offscreen 복사와 HDR 후처리

`--postprocess on`(기본 on)이면 HDR `hdrScene`과 bloom/tonemap 패스를 사용하고, 후처리 off이면 아래 `multipass`/`CopyPass` 경로를 사용합니다.

`multipass`가 켜져 있고 swapchain이 전송 대상을 지원하면 `Renderer`는 swapchain 색 이미지에 바로 그리지 않고 transient offscreen 이미지에 먼저 그립니다.

1. `RenderGraph`가 transient `sceneColor` 이미지를 만듭니다.
2. sky·scene·grid 패스가 `sceneColor`에 그립니다.
3. `CopyPass`가 `sceneColor`를 `TransferSrcOptimal`로, swapchain 이미지를 `TransferDstOptimal`로 전이한 뒤 `copyImage`로 복사합니다.
4. 그래프가 swapchain 이미지를 `Present`로 되돌립니다.
5. transient 이미지는 프레임이 끝나면 `TransientPool`에 반환됩니다.

dzn 드라이버에서는 `B8G8R8A8_SRGB` 일반 이미지를 offscreen 색 부착물로 쓰면 장치 손실이 생기므로, offscreen은 RGBA 형식을 쓰고 셰이더·clear 색에서 R/B를 맞바꿉니다.
자세한 내용은 [issues/0002](../../issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md)와 [passes/copy-pass.md](passes/copy-pass.md)에 있습니다.

### 7.1 HDR 후처리 (5-D4)

`--postprocess on`(기본 on)이면 sky·scene·grid는 transient `hdrScene`(RGBA32F)에 그리고, 그래프는 `bloomExtract → bloomBlurH → bloomBlurV → tonemap` 패스를 실행합니다. `bloomExtract`는 bright 영역을 half-resolution으로 추출하고 두 blur 패스가 가우시안 블러를 적용합니다. `tonemap`은 HDR 씬과 bloom을 합성해 exposure·ACES tonemap·clamp [0,1]로 swapchain 색 부착물에 쓰며, sRGB 부착물의 하드웨어 변환으로 출력 색 공간을 한 번만 변환합니다. 후처리 off이면 기존 직접 그리기/offscreen + `CopyPass` 경로를 그대로 사용합니다. 상세 패스 구조는 [02-components/renderer.md](../02-components/renderer.md)의 5-D4 절을 참고합니다.

---

## 8. 셰이더 입력과 자원 연결

### 8.1 일반 경로

```text
정점 버퍼 binding 0
  location 0 → inPosition (vec3)
  location 1 → inTexCoord (vec2)
  location 2 → inNormal (vec3)

set 0 binding 0 → FrameUniforms (view, projection, viewProjection, 조명, ambient, 카메라 위치와 IBL 최대 LOD)
set 1 binding 0 → baseColorTextures[64] (bindless) 또는 baseColorTexture (per-texture, sampler2D)
set 1 binding 1 → MaterialBuffer (bindless 재질 스칼라 배열)
set 2 binding 0 → ShadowParams (빛 행렬, 텍셀 크기, bias, PCF 설정)
set 2 binding 1 → uShadowMap (sampler2DShadow)
set 3 binding 0 → uPostProcessGain (sampler2D, compute 패스 출력)
set 4 binding 0 → 오브젝트 레코드 storage buffer (다중 간접 셰이더 전용)
set 5 binding 0 → uIrradianceMap (samplerCube)
set 5 binding 1 → uPrefilteredMap (samplerCube)
set 5 binding 2 → uBrdfLut (sampler2D)

push constant
  transform → 월드 모델 행렬 또는 Clip 변환
  color     → base color factor
  params.x  → texture 사용 여부
  params.y  → metallic
  params.z  → roughness
  params.w  → 공간 플래그 (0=World, 1=Clip)
```

### 8.2 인스턴스 경로

```text
정점 버퍼 binding 0
  location 0..2 → 메시 정점 위치·UV·노멀

인스턴스 버퍼 binding 1 (stride 80, VertexInputRate::Instance)
  location 3..6 → 변환 행렬의 네 vec4 열
  location 7    → 인스턴스 색 vec4

set 0 / set 1 / set 2 / set 3 / set 5 / push constant params는 일반 경로와 같다.
transform과 color는 인스턴스 속성에서 오므로 push constant에서는 사용하지 않는다.
```

### 8.3 프래그먼트 셰이더

`scene.frag`는 프래그먼트 입력으로 받은 base color, UV, 노멀, 뷰 공간 위치, 월드 위치, 월드 노멀을 사용합니다.

- Clip 공간 경로(`fragClipSpace > 0.5`)는 조명 없이 base color를 그대로 출력합니다.
- 일반 경로는 base color에 texture를 곱하고 Lambert 확산 + GGX specular + ambient + IBL 환경광을 계산합니다.
  IBL은 set 5의 irradiance·pre-filtered cubemap·BRDF LUT와 `FrameUniforms::cameraPosition`(xyz는 월드 카메라 위치, w는 pre-filtered 최대 LOD)으로 시점 의존 반사를 구합니다.
- 그림자 패스가 켜져 있으면 월드 위치와 월드 노멀로 그림자 맵을 샘플링합니다.
- offscreen 형식으로 그리는 중이면 출력 R/B를 맞바꿉니다.

---

## 9. 그래프 실행과 폴백

`RenderGraph::compile()`이 실패하면 `Renderer`는 오류를 로그로 남기고, `ScenePass`만 직접 기록하는 경로로 폴백합니다.
정상 경로에서는 그래프가 transient 자원을 실행 시작에 한 번에 꺼내고, 패스 앞 배리어를 기록하고, 마지막에 자원을 풀에 돌려줍니다.
그래프의 검증 규칙, 위상 정렬, 자원 수명, 배리어 계획, `TransientPool` 키와 실행 순서는 [render-graph.md](render-graph.md)에서 단계별로 설명합니다.

그래프 실행 뒤 `Renderer`는 다음 통계를 `lastGraphStats`에 저장합니다.

- 패스 수와 배리어 수
- transient 캐시 바이트
- material bind 수와 descriptor 갱신 수
- pipeline 수와 프레임 중 pipeline 생성 수
- 그림자 해상도와 메모리
- 배치 수와 배치당 인스턴스 중앙값
- 인스턴스 업로드 바이트, 슬롯 버퍼 수·바이트·할당 횟수

이 값들은 프레임 로그와 `--report-json` 벤치마크 리포트에 그대로 들어가고, [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md)와 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md)의 측정 근거가 됩니다.

핵심 코드는 [`src/nxt/renderer/graph/renderer_graph.cpp`](../../../src/nxt/renderer/graph/renderer_graph.cpp), [`src/nxt/renderer/renderer.cpp`](../../../src/nxt/renderer/renderer.cpp), [`src/nxt/renderer/passes/scene/scene_pass.cpp`](../../../src/nxt/renderer/passes/scene/scene_pass.cpp), [`src/nxt/renderer/passes/scene/scene_pass_record.cpp`](../../../src/nxt/renderer/passes/scene/scene_pass_record.cpp), [`src/nxt/renderer/passes/shadow/shadow_pass.cpp`](../../../src/nxt/renderer/passes/shadow/shadow_pass.cpp), [`src/nxt/renderer/passes/environment/environment_pass.cpp`](../../../src/nxt/renderer/passes/environment/environment_pass.cpp), [`src/nxt/renderer/graph/render_graph.cpp`](../../../src/nxt/renderer/graph/render_graph.cpp), [`src/nxt/renderer/scene/batch_list.cpp`](../../../src/nxt/renderer/scene/batch_list.cpp), [`src/nxt/renderer/upload/instance_upload.cpp`](../../../src/nxt/renderer/upload/instance_upload.cpp), [`shaders/scene/scene.frag`](../../../shaders/scene/scene.frag)에 있습니다.
