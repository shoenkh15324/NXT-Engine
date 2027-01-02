# Engine 컴포넌트 설계

Engine은 NXT Engine의 모든 서브시스템을 조립하고 관리하는 중심 클래스입니다.

이 문서는 Engine, FrameLoop, World가 어떤 책임을 가지는지, 서로 어떻게 연결되는지 설명합니다.

---

## 1. Engine의 책임

Engine은 다음과 같은 일을 합니다.

| 책임 | 설명 |
|---|---|
| **서브시스템 조립** | 창, 디바이스, 스와프체인, 렌더러, 프레임 루프, 잡 스케줄러 등을 생성 |
| **프레임 루프 실행** | `run()`으로 창이 닫힐 때까지 `pumpFrame()`을 반복 |
| **메시 요청** | `requestMesh()`로 비동기 메시 로딩을 요청 |
| **텍스처 요청** | `requestTexture()`로 base color 텍스처를 비동기 요청하고 예약 GPU 핸들 반환 |
| **애셋 처리** | `AssetLoader::pump()`로 완료된 메시·텍스처·데이터셋 결과를 CPU·GPU에 반영 |
| **중립 파라미터 provider** | `DataParameterProvider`를 소유하고 Live 변경을 엔진 apply 경로로 연결 (6-C5) |
| **프레임 렌더 입력 구성** | 카메라·컬링·배치 목록·조명·환경 설정을 `FrameContext`로 묶어 Renderer에 넘김 |
| **자원 해제** | 소멸자에서 모든 서브시스템을 역순으로 해제 |

---

## 2. 핵심 클래스

### Engine
- `src/nxt/engine/engine.hpp`, `engine.cpp`, `engine_input.cpp`
- 모든 서브시스템을 소유하고 수명(생명주기)을 관리합니다.
- `create()`로 생성하고, 소멸자로 역순 해제합니다.
- 입력 번역·오브젝트 픽킹·환경 단축키 처리는 `engine_input.cpp`에 분리되어 있습니다.
- `Engine`의 벤치마크 실행 구현은 `benchmark/engine_benchmark.cpp`, 리포트 포맷은 `benchmark/benchmark_log.*`에 있습니다.

### 디렉토리 구조
```text
src/nxt/engine/
├── engine.hpp / engine.cpp / engine_input.cpp
├── asset_loader.hpp / asset_loader.cpp
├── material_registry.hpp
├── frame/       # frame_loop.*, frame_stats.*
├── features/    # render_features.*, device_features.*
├── benchmark/   # engine_benchmark.cpp, benchmark_log.*
└── scene/       # scene.*, scene_proxy_bridge.*, light.hpp, material_snapshot.hpp
```
Engine 루트에는 Engine 본체와 공개 서비스만 두고, 프레임 제출·기능 설정·벤치마크·씬 모델은 책임별 하위 폴더에 둡니다.

### FrameLoop
- `src/nxt/engine/frame/frame_loop.cpp`, `frame/frame_loop.hpp`
- 한 프레임을 구성하는 자원들(command buffer, fence, semaphore 등)을 관리합니다.
- `frame()`을 호출하면 한 프레임의 명령 기록과 제출, 표시를 수행합니다.

### World
- `src/nxt/renderer/world/world.hpp`, `world.cpp`
- 렌더러가 그리는 `SceneProxy` 목록을 draw 순서대로 보관합니다.
- 각 `SceneProxy`는 모델 행렬, 월드 경계 상자, base color, 메시·텍스처 핸들, metallic·roughness, 공간, 그림자 캐스터 여부를 가집니다.

### Renderer와 BatchList
- `src/nxt/renderer/renderer.hpp`, `renderer.cpp`, `graph/renderer_graph.cpp`
- 컬링, 배칭, 인스턴스 업로드, 렌더 그래프 구성, 패스 기록을 담당합니다. 수명·자원·컬링은 `renderer.cpp`, 그래프 구성·패스 기록·통계는 `graph/renderer_graph.cpp`에 있습니다.
- `instancing`이 켜져 있으면 `Engine::recordFrame`이 `drawList`로 `batchList`를 만들고, `FrameContext`에 함께 넣어 Renderer에 넘깁니다.
- 자세한 내용은 [Renderer 컴포넌트 설계](renderer.md)에 있습니다.

---

## 3. 수명 주기 (초기화 → 실행 → 종료)

### 초기화

```mermaid
flowchart TD
    A["1. Window 생성"] --> B["2. Scheduler 생성"]
    B --> C["3. Instance → Surface → Device → Swapchain"]
    C --> D["4. Renderer 생성"]
    D --> E["5. Scheduler 시작"]
    E --> F["6. FrameLoop 생성"]
    F --> G["7. World에 객체 추가"]
    G --> H["8. run() 시작"]

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,B,C,D,E,F,G,H step
```

### 실행

```mermaid
flowchart TD
    A["while 창이 닫히지 않음"] --> B["1. 이벤트 처리 (pollEvents)"]
    B --> C["2. 프레임 루프 실행 (frame())"]
    C --> C1["이전 프레임 GPU 작업 완료 대기 (fence)"]
    C --> C2["스와프체인 이미지 획득"]
    C --> C3["명령 버퍼 기록 (컬링, 그리기)"]
    C --> C4["GPU 제출 (submit)"]
    C --> C5["화면에 표시 (present)"]
    C --> D["3. 주기적으로 성능 요약 로그 출력"]
    D --> A

    classDef step fill:#e8f5e9,stroke:#1b5e20
    class A,B,C,C1,C2,C3,C4,C5,D step
```

### 종료

```mermaid
flowchart TD
    A["1. 로딩 worker 중지 (AsyncAssetLoader stop/join)"] --> B["2. pending 메시·텍스처 요청 정리 (unload)"]
    B --> C["3. FrameLoop 해제 (fence 대기, waitIdle)"]
    C --> D["4. Scheduler 중지 및 종료 대기 (stop/join)"]
    D --> E["5. Renderer 해제 (GPU 메시·텍스처, 파이프라인, 버퍼 해제)"]
    E --> F["6. Swapchain 해제"]
    F --> G["7. Device 해제"]
    G --> H["8. Surface 해제"]
    H --> I["9. Instance 해제"]
    I --> J["10. Window 해제"]

    classDef step fill:#fff3e0,stroke:#e65100
    class A,B,C,D,E,F,G,H,I,J step
```

**중요**: FrameLoop가 먼저 해제되어야 합니다.
FrameLoop에 등록된 람다가 Renderer와 World를 참조하므로, Renderer보다 먼저 사라져야 dangling 참조를 방지할 수 있습니다.

---

## 4. 메시 요청과 처리 (2-A6, 2-A7 관련)

Engine은 비동기 메시 로딩을 지원합니다.

```mermaid
flowchart TD
    A["1. 사용자가 --mesh 경로로 메시 요청"] --> B["2. Engine::requestMesh() → AsyncAssetLoader::requestMesh()"]
    B --> B1["핸들 반환 - 즉시, 파싱 대기 안 함"]
    B --> B2["PendingMesh에 요청 시각 타이머 등록"]
    B1 --> C["3. worker 스레드가 파일 읽기 + glTF 파싱"]
    B2 --> C
    C --> D["4. 완료 이벤트가 메인 스레드로 전달"]
    D --> E["5. AssetLoader::pump()에서 처리 (pumpTextures → pumpMeshes)"]
    E --> E1["성공: CpuMesh → GPU 업로드 → World에 게시 → CPU 사본 해제 (unload)"]
    E --> E2["실패: Failed 상태로 기록 → unload → 기존 씬 유지"]
    E1 --> F["6. 프레임 종료"]
    E2 --> F

    classDef step fill:#e8f5e9,stroke:#1b5e20
    class A,B,B1,B2,C,D,E,E1,E2,F step
```

2-A7에서는 실패 시에도 기존에 그려지던 메시가 계속 유지되고, 종료 시 모든 자원이 정리되는 것을 검증합니다.

---

## 4.1 텍스처 요청과 처리 (2-B)

2-B의 base color 텍스처는 메시와 같은 비동기 경로입니다.
앱이 첫 프레임 전에 `requestTexture()`를 호출하면 GPU 핸들 슬롯을 먼저 예약해 즉시 반환하고, 파일 읽기·디코딩은 로딩 전용 worker가 수행합니다.
GPU 업로드는 프레임 경계의 `AssetLoader::pump()`에서 `uploadBytesPerFrame`·`uploadsPerFrame` 예산 안에서 끝납니다.

```mermaid
flowchart TD
    A["1. 앱이 --texture 경로로 요청"] --> B["2. Engine::requestTexture()"]
    B --> B1["3. Renderer::reserveTexture() - 예약 핸들 즉시 반환"]
    B1 --> B2["4. AsyncAssetLoader::requestTexture() - 핸들 즉시 반환"]
    B2 --> C["5. worker: 파일 읽기 + loadGltfTexture() 디코딩"]
    C --> D["6. TextureLoadCompleted 이벤트 게시"]
    D --> E["7. AssetLoader::pump()의 pumpTextures()에서 이벤트 소비"]
    E -->|"성공(CpuReady)"| F["8. 예산 안에서 Renderer::fillTexture()"]
    F --> G["9. TextureRegistry::fill() - 예약 슬롯 채움"]
    G --> H["10. 다음 프레임부터 UV sampling"]
    E -->|"no_texture_reference"| I["INFO 로그 + 예약 슬롯 파괴"]
    E -->|"실패"| J["ERROR 로그 + 예약 슬롯 파괴"]
    B1 --> K["World의 SceneProxy.texture는 요청 즉시 예약 핸들을 들고 있음"]
    I --> L["ScenePass: 1x1 흰색 fallback + baseColorFactor"]
    J --> L

    classDef step fill:#e1f5fe,stroke:#01579b
    classDef fail fill:#ffebee,stroke:#b71c1c
    class A,B,B1,B2,C,D,E,F,G,H,K step
    class I,J,L fail
```

- `requestTexture()`는 디코딩을 기다리지 않습니다.
  반환된 예약 핸들은 `find()`가 `nullptr`이므로, 업로드 완료 전까지 `ScenePass`가 1x1 흰색 fallback으로 그립니다.
- `no_texture_reference`는 실패가 아니므로 INFO 로그만 남기고 예약 슬롯을 파괴합니다.
  이후 SceneProxy의 핸들은 stale이 되어 단색 경로를 유지합니다.
- 실제 디코딩·업로드 실패만 ERROR로 남기며, 메시와 기존 씬은 바뀌지 않습니다.
- 메시와 텍스처는 서로 다른 in-flight 카운터를 써서 한쪽이 다른 쪽을 굶기지 않습니다.

---

## 4.2 한 프레임의 렌더 입력 만들기

`Engine::recordFrame`은 한 프레임의 렌더 입력을 다음 순서로 만듭니다.

1. 카메라가 켜져 있으면 현재 화면 크기로 aspect를 갱신하고 view·projection·프러스텀을 계산합니다.
2. `Renderer::cull(world, frustum, cullingEnabled, drawList)`로 이번 프레임에 보일 `SceneProxy`만 `DrawList`에 담습니다.
3. `features.instancing`이 켜져 있으면 `buildBatches(drawList.objects(), batchList)`로 배치 목록을 만듭니다.
4. 방향광 방향·색·ambient와 카메라 월드 위치를 계산합니다. 카메라 월드 위치는 매 프레임 `FrameContext::cameraPosition`으로 넘어가 IBL 시점 의존 반사에도 쓰입니다 (5-D2).
5. 환경 설정(skybox 모드·그리드·프리셋·그리드 크기), `DrawList`, `BatchList`, 조명 값을 `FrameContext`에 담아 `Renderer::record`에 넘깁니다.

`Renderer::record`는 이 `FrameContext`를 보고 인스턴스 업로드 여부, 그림자 행렬, 렌더 그래프 패스 구성을 결정합니다.
`--instancing off`이면 `batchList`를 null로 넘겨 일반 per-object 경로를 사용합니다.
환경 단축키(`1`, `2`, `3`, `4`, `Home`, `R`)와 카메라 입력은 렌더 직전에 `handleFrameInput()`에서 처리합니다.

배칭·업로드 순서는 [batching-instancing.md](../03-pipeline/batching-instancing.md), 그래프 실행은 [render-graph.md](../03-pipeline/render-graph.md), 비동기 에셋 로딩·게시는 [async-asset-loading.md](../03-pipeline/async-asset-loading.md), 입력 처리는 [camera-and-input.md](../03-pipeline/camera-and-input.md)에 이어집니다.

---

## 5. Phase 5 확장 옵션과 지표

### 5-C3 compute 동기화 지표

FrameLoop는 그래픽스 command buffer 기록 뒤 `Renderer::flushCompute()`로 compute command buffer를 제출하고, 반환된 `computeSemaphore`를 그래픽스 submit의 `SubmitDesc::computeWaitSemaphore`로 기다린다. FrameSample/FrameSummary는 `computeCpuNs/GpuNs`, `computeDispatches`, `computeTimed`를 기록하며, compute 슬롯 fence 대기는 `queue wait`에 합산한다.

## 5-C4 GPU 컬링 옵션과 검증

`--gpu-cull on|off`, `--indirect-verify on|off` 옵션을 추가했다. GPU 컬링이 활성화되면 Engine은 CPU `cull()`과 배치 루프를 건너뛰고 전체 월드 오브젝트를 FrameContext로 전달한다. 장치가 `drawIndirectCount`와 GPU 컬링 셰이더를 지원하지 않으면 CPU 5-B3 간접 경로(`indirect` 활성화)로 폴백한다. 검증 모드에서만 동기 fence 대기·readback이 발생하며 기본 측정 경로는 비동기다.

## 5-C5 다중 간접 옵션과 폴백

`--multi-indirect on|off` 옵션을 추가했다. 활성화하면 Engine은 `indirect`/`gpuCull` 조합에 맞춰 CPU 컬링 목록 또는 전체 월드 오브젝트를 다중 간접 경로에 넘기고, 인스턴싱 배치 목록 생성은 건너뛴다. `drawIndirectCount`, `shaderDrawParameters`, GPU 컬링 compute 셰이더와 bindless/per-texture indirect scene 셰이더가 없으면 경고를 남기고 5-B/5-C4 경로로 폴백한다. `--multi-indirect off`는 기존 경로를 그대로 사용한다.

## 5-C6 GPU 구동 측정 지원

`ResourceSnapshot`과 stress frame-lifetime 검증이 `indirectBufferCount/Bytes/AllocationCount`와 5-D6에서 추가한 `bindlessAllocations/Reallocations/MemoryBytes`, `iblMemoryBytes`, `postprocessMemoryBytes`를 함께 비교하도록 확장해 300프레임 동안 GPU cull·multi 슬롯, bindless 힙, IBL·후처리 자원과 인스턴스·transient·descriptor·pipeline 상태가 늘지 않는지 확인한다. 벤치마크 리포트의 `indirectBuffers/Bytes/Allocations`에는 CPU 간접 업로더와 GPU cull·multi writer 슬롯이 합산된다. 5-C6 측정 결과와 기본값·게이트 C 판정은 `docs/benchmarks/phase5/phase5-c6.md`에 기록했고, 5-C5 GPU 컬링 부채 해소에서 100k GPU 컬링 compute·메모리 부채를 해결해 슬롯 36버퍼·190,840,896B(182.0MiB), 100k compute 2.53ms로 갱신했다. `recordCompute`가 cull 3단계 dispatch 수를 반환하므로 `computeDispatches`에도 반영된다.

## 6-C5 데이터 상태·파라미터 provider

`Engine`은 `assets::dataset::DataParameterProvider`를 소유하고 `dataParameterProvider()`·
`dataParameterState()`·`setDataParameter()`를 공개합니다. `EngineDesc::dataParameters`가 주어지면
시작 시 검증해 `volumeSize`·`rayMarchSteps`·TF 프리셋을 RenderFeatures/렌더러 생성에 반영하고,
`Engine::setDataParameter`는 검증된 변경만 callback으로 적용합니다. 현재 callback은
`rayMarchSteps`(다음 프레임 push constant)와 TF 프리셋·컬러맵(기존 예산 LUT 업로드)을 연결합니다.
나머지 Live/Rebuild 항목의 렌더러 적용은 6-D2/D3/D4가 같은 descriptor·provider를 유지한 채 확장합니다.
벤치마크 결과는 `dataParameters` 스냅숏을 남기고 `benchmark: data parameters` 로그·JSON
`dataParameters`가 같은 키·값을 기록합니다.

## 5-D1·5-D2 IBL 옵션과 시점 의존 반사

`RenderFeatures::ibl`(기본 on)과 `RenderFeatures::skybox`(기본 `SkyboxMode::Cubemap`)를 `--ibl on|off`, `--skybox procedural|cubemap|off`로 정한다. `--ibl off`이면 `RendererIblDesc::enabled=false`로 전달되어 zero cubemap·zero BRDF LUT·최대 LOD 0이 바인딩되고, cubemap skybox 요청은 경고 후 `procedural`로 폴백한다. `2` 키는 IBL on이면 `procedural → cubemap → off`를 순환하고, off이면 `procedural ↔ off`를 토글하며 `environment: skybox=...` 로그를 남긴다. Engine은 매 프레임 카메라 월드 위치를 `FrameContext::cameraPosition`으로 넘기고, `Renderer`/`ScenePass`가 정적 IBL 자원을 재생성하지 않은 채 `FrameUniforms::cameraPosition`과 view 행렬만 갱신해 반사를 시점에 맞춘다.

---

## 6. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/engine/engine.hpp` | Engine 클래스·BenchmarkResult·DataParameter provider 공개 API 선언 |
| `src/nxt/engine/engine.cpp` | Engine 수명·프레임 기록·장면 전환·중립 파라미터 apply 구현 |
| `src/nxt/engine/engine_input.cpp` | Engine 입력 번역·픽킹·환경 단축키 처리 |
| `src/nxt/engine/frame/frame_loop.hpp` | FrameLoop 클래스 선언 |
| `src/nxt/engine/frame/frame_loop.cpp` | FrameLoop 구현 (acquire·submit·present) |
| `src/nxt/engine/frame/frame_stats.hpp` | FrameStats·FrameSummary 선언 |
| `src/nxt/engine/frame/frame_stats.cpp` | FrameStats 구현 (p50/p95 집계) |
| `src/nxt/engine/benchmark/engine_benchmark.cpp` | Engine::runBenchmark 구현 |
| `src/nxt/engine/benchmark/benchmark_log.hpp` | 벤치마크·프레임 로그 포맷터 선언 |
| `src/nxt/engine/benchmark/benchmark_log.cpp` | key/value 필드 빌더 기반 로그 포맷터 구현 |
| `src/nxt/engine/asset_loader.hpp` | AssetLoader 선언 (에셋 게시·예산) |
| `src/nxt/engine/asset_loader.cpp` | AssetLoader 구현 (GPU 업로드·World 게시) |
| `src/nxt/engine/material_registry.hpp` | 머티리얼 레지스트리 계약 |
| `src/nxt/engine/features/device_features.hpp` | 장치 기능 판정 로그·리포트 문자열 선언 |
| `src/nxt/engine/features/device_features.cpp` | 장치 기능 판정 로그·리포트 문자열 구현 |
| `src/nxt/engine/features/render_features.hpp` | RenderFeatures 설정 선언 |
| `src/nxt/engine/features/render_features.cpp` | RenderFeatures 구현 |
| `src/nxt/engine/scene/scene.hpp` | Scene·SceneObject 선언 |
| `src/nxt/engine/scene/scene.cpp` | Scene 구현 |
| `src/nxt/engine/scene/scene_proxy_bridge.hpp` | SceneObject→SceneProxy 변환 선언 |
| `src/nxt/engine/scene/scene_proxy_bridge.cpp` | 변환 구현 |
| `src/nxt/renderer/world/world.hpp` | World 클래스 선언 |
| `src/nxt/renderer/world/world.cpp` | World 구현 |
| `src/nxt/renderer/world/scene_proxy.hpp` | SceneProxy 구조 |
| `src/nxt/renderer/scene/batch_list.hpp` | BatchList·InstanceData 선언 |
| `src/nxt/renderer/upload/instance_upload.hpp` | InstanceUploader 선언 |
| `src/nxt/renderer/passes/scene/scene_pass.hpp` | ScenePass 선언 |
| `src/nxt/renderer/passes/environment/environment_pass.hpp` | EnvironmentPass 선언 |
| `src/nxt/renderer/passes/shadow/shadow_pass.hpp` | ShadowPass 선언 |
| `src/nxt/renderer/graph/render_graph.hpp` | RenderGraph 선언 |
