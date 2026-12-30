# 렌더 그래프 적용 상세

이 문서는 NXT Engine의 현재 렌더러가 `RenderGraph`를 실제로 어떻게 사용하는지 설명합니다.
패스 하나하나의 내부 동작은 [passes/](passes/) 아래 문서에서 따로 다루고, 여기서는 "패스를 선언하고 검증하고 실행하는 틀"에 집중합니다.

전체 렌더링 흐름은 [rendering.md](rendering.md)를 먼저 보면 이해하기 쉽습니다.
바인드리스/간접 드로우 아키텍처가 그래프에서 어떻게 배리어·transient 수명과 연계되는지는 [../02-components/bindless-indirect.md](../02-components/bindless-indirect.md) §2를 참고하세요.

---

## 1. Renderer 안에서 그래프가 놓인 위치

`RenderGraph`는 프레임마다 새로 만듭니다.
`Renderer::record()`는 스택에 `RenderGraph graph;`를 만들고, 이번 프레임에 필요한 패스만 선언한 뒤 컴파일하고 바로 실행합니다.
그래프 객체 자체는 프레임 사이에 유지되지 않습니다.

```mermaid
sequenceDiagram
    participant R as Renderer::record
    participant IU as InstanceUploader
    participant RG as RenderGraph
    participant TP as TransientPool
    participant P as Pass 콜백

    R->>IU: batchList가 있으면 upload/clearFrame
    R->>R: shadow 행렬·그림자 파라미터 계산
    R->>RG: importResource / createResource
    R->>RG: addPass(shadow, sky, scene, grid, copy)
    R->>RG: compile()
    RG-->>R: CompileResult(passOrder, lifetimes, passPlans, finalBarriers)
    alt 컴파일 성공
        R->>RG: execute(encoder, context, compiled, pool, resolveImage)
        RG->>TP: transient 자원 acquire
        loop passOrder
            RG->>RG: 패스 앞 배리어 기록
            RG->>P: 콜백 호출
            P-->>RG: 패스 기록 완료
        end
        RG->>RG: finalBarriers 기록
        RG->>TP: releaseAll()
    else 컴파일 실패
        R->>R: ScenePass 직접 기록 fallback
    end
```

`Renderer::buildGraph()`가 자원 import·생성과 패스 선언을 맡고, `RenderGraph::compile()`이 검증·순서·배리어·수명을 계산하고, `RenderGraph::execute()`가 실제 기록을 진행합니다.

---

## 2. 자원 등록: persistent와 transient

그래프에 등록하는 자원은 두 종류입니다.

| 종류 | 등록 방법 | 실제 메모리 소유자 | 이 엔진의 예 |
|---|---|---|---|
| persistent 자원 | `importResource()` | 그래프 밖 | swapchain 색 이미지, 프레임 루프 깊이 이미지, `ShadowPass` 그림자 맵 |
| transient 자원 | `createResource()` | `TransientPool` | 멀티패스 offscreen `sceneColor` |

### 2.1 resource reference와 descriptor

모든 자원은 등록 순서를 가리키는 `ResourceRef`로 참조합니다.
`ResourceDesc`에는 이름, 형식, 크기, 밉 수, 배열 레이어 수가 들어갑니다(5-D3).
이름이 비었거나 형식이 `Undefined`거나 크기·밉 수·레이어 수가 0이거나 같은 이름이 이미 있으면 등록이 거부됩니다.
`importResource()`도 밉·레이어 수를 받아 배리어 범위로 씁니다. 0이면 거부합니다.

임시 자원 `sceneColor`는 다음 값으로 만듭니다.

```text
이름: sceneColor
형식: offscreenColorFormatFor(swapchainFormat)
크기: FrameContext::extent
밉: 1
```

swapchain이 BGRA 계열이면 offscreen 형식은 RGBA 계열로 바꿉니다.
이 형식 선택 이유는 [passes/copy-pass.md](passes/copy-pass.md)에서 자세히 설명합니다.

### 2.2 imported 자원의 시작·종료 상태

`importResource()`는 자원의 프레임 시작 상태(`initialUsage`)와 모든 패스 뒤에 돌려줄 상태(`finalUsage`)를 받습니다.

| 자원 | 시작 usage | 종료 usage | 비고 |
|---|---|---|---|
| `shadowMap` (그림자 켜짐) | `Sampled` | `Sampled` | ShadowPass가 DepthWrite로 쓰고 ScenePass가 Sampled로 읽습니다. |
| `color` (multipass 켜짐) | `Present` | `Present` | CopyPass가 TransferDst로 쓰고 마지막에 Present로 돌려놓습니다. |
| `color` (직접 그리기) | `ColorAttachment` | 없음 | RenderPass가 final layout을 `PresentSrc`로 직접 맞춥니다. |
| `depth` | `DepthWrite` | 없음 | ScenePass가 깊이를 쓰고, Grid가 읽습니다. |
| IBL 세 자원 (irradiance·prefiltered·BRDF, 5-D3) | 생성 프레임: `Undefined` / 이후: `Sampled` | 생성 프레임: `Sampled` / 이후: 없음 | GPU IBL 패스가 StorageWrite로 1회 기록하고 main·sky 패스가 Sampled로 읽습니다. |

종료 usage가 있는 자원은 모든 패스 뒤에 현재 usage와 다르면 `finalBarriers`가 계획됩니다.
종료 usage가 없으면 마무리 배리어를 만들지 않고, 각 렌더 패스의 `finalLayout` 설정에 맡깁니다.

### 2.3 자원을 resolve하는 방법

그래프는 imported 자원의 `rhi::Image` 핸들을 직접 들고 있지 않을 수 있습니다.
그래서 실행할 때 `resolveImage` 콜백을 받습니다.
`Renderer::record()`는 이 콜백에서 `ResourceRef`가 swapchain 색, 깊이, 그림자 맵 중 무엇인지 비교해 실제 `rhi::Image`를 돌려줍니다.

transient 자원은 `TransientPool`에서 꺼낸 할당의 이미지와 뷰를 씁니다.
패스 콜백은 `PassResources::image(ref)`와 `PassResources::view(ref)`로 자기 자원을 찾습니다.
이 창구를 쓰는 이유는 transient 이미지 핸들이 프레임 밖으로 새지 않게 하기 위해서입니다.

---

## 3. 패스 선언

`Renderer::buildGraph()`는 기능 토글에 따라 다음 패스를 선언합니다.

| 패스 | 선언 조건 | 읽기 | 쓰기 | 주요 의존성 |
|---|---|---|---|---|
| `compute` | `ComputePass` 활성 | 없음 | `computeOutput` — `StorageWrite` | 그래픽스 또는 compute encoder에 기록되며 ScenePass가 set 3으로 gain을 소비합니다 (5-C3). |
| `iblIrradiance`/`iblPrefilter`/`iblBrdf` | IBL 자원 미생성(첫 프레임) | 없음 | 각 IBL 자원 — `StorageWrite` | 그래픽스 encoder에 render pass 밖 dispatch로 기록되며 sky·scene 소비자보다 앞입니다 (5-D3). |
| `bloomExtract`/`bloomBlurH`/`bloomBlurV`/`tonemap` | 후처리 on (`PostProcessPass`) | `hdrScene`/bloom 이전 패스 — `Sampled` | 중간 HDR·bloom 자원 또는 후처리 최종 swapchain 색 — `ColorAttachment` | 후처리 on이면 `copy` 대신 tonemap이 swapchain 색 부착물에 `PresentSrc`로 씁니다 (5-D4). |
| `shadow` | `ShadowPass`가 valid | 없음 | `shadowMap` — `DepthWrite` | 그림자 맵을 쓰는 첫 생산자입니다. |
| `sky` | `skybox != Off` (`procedural`/`cubemap`) | 없음 | `sceneTarget` — `ColorAttachment` | ScenePass보다 먼저 선언되어 하늘을 먼저 칠합니다. |
| `scene` | 항상 | `shadowMap` — `Sampled` (그림자 켜짐일 때) | `sceneTarget` — `ColorAttachment`, `depth` — `DepthWrite` | 그림자 맵 생산자 뒤, 깊이 소비자(grid) 앞입니다. |
| `grid` | `grid` on | `depth` — `DepthRead` | `sceneTarget` — `ColorAttachment` | ScenePass가 쓴 깊이를 읽으므로 ScenePass 뒤입니다. |
| `copy` | `useOffscreen` on | `sceneTarget` — `TransferSrc` | `color` — `TransferDst` | offscreen 색 생산자(scene/grid) 뒤이며 최종 복사입니다. |

여기서 `sceneTarget`은 멀티패스면 transient `sceneColor`, 직접 그리기면 imported `color`입니다.

### 3.1 색 부착물에 여러 패스가 쓰는 이유

`sky`, `scene`, `grid`는 모두 같은 `sceneTarget` 색 이미지에 씁니다.
일반적으로 같은 자원을 두 패스가 쓰면 `DuplicateWrite` 오류입니다.
하지만 색 부착물끼리는 선언 순서대로 이어지는 렌더링으로 보고 예외적으로 허용합니다.

```cpp
const bool sequentialAttachments = (access.usage == ResourceUsage::ColorAttachment) &&
                                   (firstWriteUsage[resourceIndex] == ResourceUsage::ColorAttachment);
```

대신 실제 순서는 선언 순서와 읽기 의존성이 함께 결정합니다.
sky가 scene보다 먼저 선언되어 있고, scene은 sky의 결과를 `Load`로 이어받습니다.
grid는 scene이 만든 깊이를 읽으므로 scene 뒤에 실행됩니다.
copy는 scene/grid가 쓴 offscreen 색을 읽으므로 마지막에 실행됩니다.

### 3.2 sky가 꺼졌을 때와 그림자가 꺼졌을 때

- `skybox`가 `Off`이면 `sky` 패스를 선언하지 않고, ScenePass의 색 부착물 `colorLoadOp`를 `Clear`로 바꿉니다. `procedural`과 `cubemap`은 둘 다 같은 `sky` 패스를 쓰며 `EnvironmentPass::recordSky()`가 배경 방식만 고릅니다.
- `shadow`가 꺼지면 `ShadowPass` 자체가 만들어지지 않으므로 `shadowMap` import와 `shadow` 선언을 건너뜁니다. ScenePass도 그림자 읽기를 선언하지 않습니다.
- `grid`가 꺼지면 `grid` 패스를 선언하지 않고, ScenePass의 깊이 저장 여부(`storeDepth`)가 false가 됩니다.
- `multipass`가 꺼지면 transient `sceneColor`와 `copy` 패스를 만들지 않고 swapchain 색에 직접 그립니다.
- `postprocess`가 켜지면 `copy` 대신 `bloomExtract`/`bloomBlurH`/`bloomBlurV`/`tonemap` 패스를 선언하고, HDR `hdrScene`을 transient로 만듭니다.
- `compute` 패스는 `ComputePass`가 활성일 때만 선언되며, GPU 컬링·다중 간접 writer의 compute dispatch는 `IndirectGpuWriter`가 별도 encoder에 기록합니다 (5-C4~C6).

---

## 4. compile: 검증과 순서 결정

`RenderGraph::compile()`은 다음 순서로 동작합니다.

1. 자원 참조와 usage 검사, 중복 쓰기 검사
2. 생산자 없는 transient/미import 자원 검사
3. 생산자→소비자 의존성으로 위상 정렬
4. 자원별 첫·마지막 사용 수명 계산
5. 패스별 배리어와 마무리 배리어 계획 생성

### 4.1 거부되는 오류

| 오류 | 언제 발생하나 |
|---|---|
| `UnknownResource` | 패스가 등록되지 않았거나 범위를 벗어난 `ResourceRef`를 참조했습니다. |
| `InvalidUsage` | 읽기 목록에 `ColorAttachment` 같은 쓰기 usage를 넣거나, 쓰기 목록에 읽기 usage를 넣었습니다. `Present`와 `Undefined`는 패스 접근에 쓸 수 없습니다. |
| `DuplicateWrite` | 같은 패스가 자원을 두 번 쓰거나, 색 부착물이 아닌 자원을 여러 패스가 썼습니다. |
| `MissingProducer` | import하지 않고 아무 패스도 쓰지 않는 자원을 읽으려 했습니다. |
| `Cycle` | 패스 사이 의존성이 순환합니다. |

`Present`와 `Undefined`는 프레임 시작·종료 상태를 뜻하는 값이라 패스의 reads/writes에는 넣을 수 없습니다.

### 4.2 위상 정렬과 결정적 순서

각 소비자 패스는 자기를 읽는 자원의 생산자 패스로부터 간선을 받습니다.
준비된 패스들 중에서는 **선언 인덱스가 가장 작은 패스**를 먼저 꺼내는 Kahn 위상 정렬을 씁니다.
그래서 의존성이 같으면 항상 같은 패스 순서가 나옵니다.

기본 설정에서 선언 순서는 `shadow → sky → scene → grid → copy`이고, 그림자 맵·깊이·offscreen 색 의존성도 같은 방향이라 결과 순서도 `shadow,sky,scene,grid,copy`입니다.
그래프 패스 순서가 이전 프레임과 달라졌을 때만 `graph order: ...` INFO 로그를 남깁니다.

---

## 5. 자원 수명과 배리어 계획

컴파일이 성공하면 자원마다 `ResourceLifetime`을 만듭니다.

- `firstPass`: 실행 순서에서 자원이 처음 닿는 선언 인덱스
- `lastPass`: 마지막으로 닿는 선언 인덱스
- `transient`: imported가 아니면 true

수명 자체는 아직 메모리 재사용에 쓰지 않습니다.
현재 `TransientPool`은 자원이 동시에 살아 있으면 서로 다른 할당을 주고, 수명이 끝났다고 다른 자원의 메모리를 겹쳐 쓰지는 않습니다.
수명 정보는 수집·추적과 향후 aliasing 확장을 위한 기반입니다.

### 5.1 배리어가 필요하다고 판단하는 조건

배리어 계획은 imported 자원의 시작 usage를 이전 상태로 두고 실행 순서를 훑습니다.
패스 하나에서 자원이 닿으면 읽기보다 쓰기를 우선해 목적 usage 하나를 정합니다.
다음 중 하나면 그 패스 앞에 `BarrierStep`을 만듭니다.

- 이전 사용 기록이 없음 (첫 사용)
- 이전 usage와 목적 usage가 다름
- 이전 접근이 쓰기였음 (같은 usage라도 write-after-write/read-after-write 동기화가 필요)

자원을 쓰지 않는 패스에서는 배리어를 만들지 않습니다.

### 5.2 usage를 layout·stage·access로 옮기기

배리어를 기록할 때 `ResourceUsage`는 RHI 이미지 배리어 값으로 변환됩니다.

| ResourceUsage | layout | stage | access |
|---|---|---|---|
| `ColorAttachment` | `ColorAttachmentOptimal` | `ColorAttachmentOutput` | `ColorAttachmentWrite` |
| `DepthRead` | `DepthStencilAttachmentOptimal` | `LateFragmentTests` | `DepthStencilAttachmentRead` |
| `DepthWrite` | `DepthStencilAttachmentOptimal` | `LateFragmentTests` | `DepthStencilAttachmentWrite` |
| `Sampled` | `ShaderReadOnlyOptimal` | `FragmentShader` | `ShaderRead` |
| `TransferSrc` | `TransferSrcOptimal` | `Transfer` | `TransferRead` |
| `TransferDst` | `TransferDstOptimal` | `Transfer` | `TransferWrite` |
| `StorageRead` / `StorageWrite` | `General` | `FragmentShader` | `ShaderRead` / `ShaderWrite` |
| `Present` | `PresentSrc` | `BottomOfPipe` | 없음 |
| `Undefined` | `Undefined` | `TopOfPipe` | 없음 |

깊이 usage가 원본이나 목적에 있으면 배리어 aspect를 `Depth`로 기록합니다.
`Present`에서 시작하는 전이는 이전 내용을 어차피 덮어쓰므로 `oldLayout`을 `Undefined`로 두고 `TopOfPipe`에서 시작합니다.
`Undefined`에서 시작하는 전이도 `oldLayout`을 `Undefined`로 두고 `TopOfPipe`에서 시작합니다(5-D3). 배리어는 자원의 밉 수·배열 레이어 수 전체를 덮습니다 — IBL pre-filtered 큐브맵은 밉 5단계·6면 전체가 한 번에 전이됩니다.

### 5.3 렌더 패스 시작이 맡는 전이

목적 usage가 `ColorAttachment`이거나 `DepthWrite`인 배리어는 `execute()`에서 기록하지 않습니다.
그 전이는 `beginRenderPass()`가 부착물 초기 전이로 처리합니다.
대신 배리어 계획과 `barrierCount` 통계에는 남아 있습니다.

이 규칙 덕분에 ScenePass 앞의 색·깊이 전이는 RenderPass가 맡고, ScenePass가 DepthWrite로 쓴 깊이를 Grid가 DepthRead로 읽는 전이처럼 첨부 사용이 아닌 전이만 그래프가 직접 기록합니다.

### 5.4 마무리 배리어

모든 패스 뒤에는 imported 자원의 `finalUsage`로 돌아가는 배리어를 기록합니다.
예를 들어 멀티패스의 `color`는 마지막 CopyPass가 `TransferDst`로 쓴 뒤 `Present`로 돌아가야 swapchain present가 가능합니다.
그림자 맵은 마지막 ScenePass가 `Sampled`로 읽었고 종료 상태도 `Sampled`라 추가 배리어가 필요 없습니다.

---

## 6. execute와 TransientPool

`RenderGraph::execute()`는 컴파일 결과를 받아 실제 명령을 기록합니다.

```mermaid
flowchart TD
    A["compile 결과 확인"] --> B["transient 자원마다 pool.acquire(key)"]
    B --> C["PassResources resolver 구성"]
    C --> D["passOrder 순서로 반복"]
    D --> E["첨부usage가 아닌 배리어 기록"]
    E --> F["패스 콜백 호출"]
    F --> D
    D --> G["finalBarriers 기록"]
    G --> H["pool.releaseAll()"]
```

### 6.1 transient 풀 키

같은 transient 자원에 닿는 모든 reads/writes의 usage를 모아 이미지 용도 플래그의 합집합을 만듭니다.
풀 키는 다음 네 값이 모두 같아야 같은 항목으로 봅니다.

- 형식
- 크기
- 밉 수
- 이미지 용도 플래그

`acquire()`는 아직 꺼내지 않은 같은 키 항목이 있으면 재사용하고, 없으면 `createImage` 팩토리로 새로 만듭니다.
꺼낸 항목은 `checkedOut`으로 표시되어 같은 프레임의 다른 자원에 다시 내주지 않습니다.
메모리 aliasing이 없으므로 동시에 살아 있는 두 자원이 같은 이미지를 공유하는 일은 없습니다.

`execute()`가 끝나면 `releaseAll()`로 꺼내 둔 항목을 모두 반납합니다.
이미지는 파괴하지 않고 풀에 남으므로 다음 프레임 같은 크기·형식이면 새로 만들지 않습니다.
`Renderer` 소멸 시 `destroyAll()`이 view→image 순서로 실제 자원을 해제합니다.

### 6.2 추정 크기와 통계

`TransientPool::cachedBytes()`는 형식별 픽셀 바이트 수와 밉 체인으로 계산한 추정치를 합칩니다.
이 값이 `transientBytes` 통계로 로그·JSON 리포트에 들어갑니다.
실제 드라이버 할당 크기는 RHI로 알 수 없으므로 비교용 추정치입니다.

---

## 7. 그래프 통계와 폴백

### 7.1 GraphStats

`Renderer::record()`는 그래프 실행 뒤 다음 값을 `lastGraphStats`에 저장합니다.

| 필드 | 의미 |
|---|---|
| `passCount` | 이번 프레임에 선언한 패스 수 |
| `barrierCount` | 컴파일이 계획한 배리어 단계 수와 마무리 배리어 수의 합. 실행 시 RenderPass에 맡긴 첨부 전이도 포함합니다. |
| `transientBytes` | transient 풀에 캐시된 바이트 추정치 |
| `materialBinds`, `descriptorUpdates` | ScenePass의 재질 set bind 수와 누적 descriptor 기록 수 |
| `pipelineCount`, `pipelineCreations` | 씬 파이프라인 수와 프레임 중 생성 수 |
| `shadowResolution`, `shadowMemoryBytes` | 그림자 맵 해상도와 예상 메모리 |
| `batches`, `instancesPerDraw` | 배치 목록 통계 |
| `instanceUploadBytes`, `instanceBufferCount`, `instanceBufferBytes`, `instanceAllocationCount` | 인스턴스 업로드 슬롯 통계 |

### 7.2 컴파일 실패 시 폴백

`buildGraph()`가 자원 import에 실패하거나 `compile()`이 오류를 내면 `Renderer::record()`는 오류를 로그로 남기고 `ScenePass`만 직접 기록합니다.
이 폴백 경로는 그래프의 그림자·하늘·그리드·offscreen 복사를 쓰지 않고, `makeRenderPassDesc(context, kClearColor)`로 만든 렌더 패스에 씬만 그립니다.
그림자가 켜져 있어도 폴백에서는 shadow pass를 실행하지 않으므로, 폴백은 "그래프가 정상 구성되지 않았을 때 최소한 씬이라도 보여 주는" 안전경로입니다.
폴백 프레임에서도 GPU IBL 생성이 필요하면 배리어 포함 직접 기록으로 1회 생성합니다(5-D3).

그림자가 꺼진 정상 경로에서도 shadow 구간 GPU timestamp는 한 번 기록해 두어, 타임스탬프 조회가 비어 있지 않게 처리합니다.

---

## 8. compute 도메인과 배리어 (5-C3)

`PassDesc::domain`이 `Compute`인 패스는 `RenderGraph::execute(encoder, computeEncoder, ...)`에서 compute encoder에 기록된다. compute 자원의 `StorageRead`/`StorageWrite` 배리어는 `ComputeShader` stage를 사용하며, compute 전용 큐에서는 지원하지 않는 그래픽스 stage를 compute 호환 stage로 보정한다. `computeOutput`은 `StorageWrite -> Sampled` 배리어로 ScenePass가 소비한다.

---

## 9. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/renderer/graph/render_graph.hpp`](../../../src/nxt/renderer/graph/render_graph.hpp) | `ResourceUsage`, `ResourceRef`, `PassDesc`, `CompileResult`, 공개 API |
| [`src/nxt/renderer/graph/render_graph.cpp`](../../../src/nxt/renderer/graph/render_graph.cpp) | 검증, 위상 정렬, 수명, 배리어 계획, 실행 |
| [`src/nxt/renderer/graph/transient_pool.hpp`](../../../src/nxt/renderer/graph/transient_pool.hpp) | 풀 키, 할당 구조, 공개 API |
| [`src/nxt/renderer/graph/transient_pool.cpp`](../../../src/nxt/renderer/graph/transient_pool.cpp) | 이미지 용도 변환, 배리어 기록, 풀 acquire/release |
| [`src/nxt/renderer/graph/renderer_graph.cpp`](../../../src/nxt/renderer/graph/renderer_graph.cpp) | `buildGraph()`, 자원 import, 패스 선언, `record()` 폴백·통계 |
| [`src/nxt/renderer/renderer.cpp`](../../../src/nxt/renderer/renderer.cpp) | Renderer 수명·자원·컬링·패스 리소스 생성 |

관련 문서: [rendering.md](rendering.md), [passes/scene-pass.md](passes/scene-pass.md), [passes/shadow-pass.md](passes/shadow-pass.md), [passes/environment-pass.md](passes/environment-pass.md), [passes/copy-pass.md](passes/copy-pass.md).
