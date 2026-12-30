# 엔진 초기화 시퀀스

Sandbox의 셰이더 로딩부터 Engine 서브시스템 조립, Renderer 패스·descriptor·인스턴스 슬롯 준비까지의 흐름을 설명합니다.

---

## 1. 전체 호출 관계

```mermaid
flowchart TD
    A["main()"] --> A1["SPIR-V 27개 읽기<br/>scene 변형 10, sky·cubemap·grid·shadow 7, compute 6, postprocess 4"]
    A --> B["Engine::create()"]
    B --> B1["Window 생성"]
    B --> B2["Engine 생성자"]
    B2 --> B2a["StdThreadSource·Scheduler 생성"]
    B2 --> B2b["Instance → Surface → Device → DeviceFeatures 조회 → Swapchain 생성"]
    B2 --> B2c["프레임 Scheduler start"]
    B2 --> B2d["multipass 지원 확인"]
    B2 --> B2e["Renderer 생성"]
    B2e --> B2e1["texture descriptor layout·pool·sampler<br/>IBLProbe(set 5·스카이 set 0)·PostProcessPass<br/>EnvironmentPass·ShadowPass·TransientPool·InstanceUploader"]
    B2e --> B2e2["1x1 흰색 fallback, set 2 shadow descriptor<br/>instance slot 16개 예약, ScenePass 생성"]
    B2 --> B2f["AssetLoader 생성·start, 첫 씬 세대 설정"]
    B2 --> B2g["카메라 초기화, FrameLoop 생성·콜백 등록"]
    B2 --> B2h["Renderer에 지연 파괴 큐 연결"]
    A --> C["씬 구성: demo/mesh/objects/shadow-fixture/instances"]
    A --> D["Engine::run() 또는 runBenchmark()"]
    D --> D1["pumpFrame() 반복"]
    A --> E["Engine 소멸 및 자원 해제"]

    classDef root fill:#e1f5fe,stroke:#01579b
    classDef node fill:#e8f5e9,stroke:#1b5e20
    class A root
    class A1,B,B1,B2,B2a,B2b,B2c,B2d,B2e,B2e1,B2e2,B2f,B2g,B2h,C,D,D1,E node
```

핵심 코드: [`apps/sandbox/main.cpp`](../../../apps/sandbox/main.cpp), [`apps/sandbox/engine_factory.cpp`](../../../apps/sandbox/engine_factory.cpp), [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp), [`src/nxt/renderer/renderer.cpp`](../../../src/nxt/renderer/renderer.cpp).

---

## 2. 초기화 시퀀스 다이어그램

```mermaid
sequenceDiagram
    participant Main as main
    participant Engine
    participant Window
    participant RHI
    participant Renderer
    participant Passes as Environment/Shadow/ScenePass
    participant Assets as AssetLoader
    participant FrameRunner as FrameLoop
    participant Jobs as Scheduler

    Main->>Main: loadEngineShaders() — 27개 SPIR-V
    Main->>Engine: Engine::create(desc)
    Engine->>Window: createWindow()
    Engine->>Engine: Engine(desc, window)
    Engine->>Engine: StdThreadSource, Scheduler(workerCount, 64)
    Engine->>RHI: Instance → Surface → Device → Swapchain
    Note over RHI: Swapchain::create가 present mode 지원을 확인하고<br/>미지원이면 FIFO로 폴백
    Engine->>Jobs: scheduler_.start(threadSource_)
    Engine->>Engine: swapchain.supportsTransferDst() 확인
    Engine->>Renderer: Renderer(device, scheduler, RendererDesc)
    Renderer->>RHI: texture set layout, pool(256), sampler
    Renderer->>Renderer: IBLProbe 생성 — persistent IBL 이미지·set 5·스카이 set 0·GPU IBL 파이프라인(데이터는 첫 프레임 그래프가 기록)
    Renderer->>Passes: postProcessPass_ 생성 — bloom·tonemap 파이프라인 3종, sampler, frame slot descriptor
    Renderer->>Passes: envPass_ 생성 — procedural/cubemap sky·grid 파이프라인(형식별), grid uniform 16슬롯
    Renderer->>Passes: shadowPass_ 생성 — 켜져 있으면 map/view 2개/sampler/깊이 파이프라인
    Renderer->>Renderer: TransientPool 생성 팩토리, MeshUploader, TextureUploader
    Renderer->>Renderer: createWhiteTexture() — 1x1 흰색 fallback
    Renderer->>Renderer: createShadowDescriptors() — set 2 layout/pool/16슬롯, fallback depth
    Renderer->>Renderer: instancing이면 instanceUploader.reserveAll(16)
    Renderer->>Passes: ScenePass 생성 — 셰이더 계약 검증(set 5 포함), set 0~5 layout 연결, 프레임 uniform 16슬롯, 파이프라인 캐시, 단위 삼각형
    Engine->>Assets: AssetLoader 생성 (AssetManager, AsyncAssetLoader, MaterialRegistry)
    Engine->>Assets: start() — 로딩 전용 worker 시작
    Engine->>Assets: setSceneGeneration(sceneGeneration_)
    Engine->>Engine: 카메라 aspect·캐시 행렬·CameraController 준비
    Engine->>FrameRunner: FrameLoop::create(device, swapchain, recordFrame 콜백)
    FrameRunner->>FrameRunner: createDepthTarget(), createFrames()
    Engine->>FrameRunner: setProfilerEnabled(), deletion() 연결
    Engine-->>Main: Engine
    Main->>Main: buildSceneWorld() — requestTexture/requestMesh/addObject
    Main->>Engine: run() / runBenchmark()
```

---

## 3. 셰이더 로딩

Sandbox의 `loadEngineShaders()`는 다음 27개 SPIR-V를 읽습니다.

| 셰이더 | 사용처 |
|---|---|
| `scene.vert.spv`, `scene.frag.spv`, `scene_instanced.vert.spv`, `scene_indirect.*.spv`, `scene_pertexture.*.spv` (10개) | ScenePass 일반·인스턴스·간접·per-texture 경로 |
| `sky.vert.spv`, `sky.frag.spv`, `sky_cubemap.frag.spv` | EnvironmentPass procedural sky와 cubemap 스카이박스 |
| `grid.vert.spv`, `grid.frag.spv` | EnvironmentPass grid |
| `shadow.vert.spv`, `shadow.frag.spv` | ShadowPass 깊이 전용 |
| `indirect_compact.comp.spv`, `indirect_cull.comp.spv`, `postprocess_gain.comp.spv` | 간접 인수 compute·GPU 컬링·후처리 gain compute |
| `ibl_irradiance.comp.spv`, `ibl_prefilter.comp.spv`, `ibl_brdf.comp.spv` | GPU IBL 패스의 irradiance·pre-filtered·BRDF LUT 적분 (5-D3) |
| `postprocess.vert.spv`, `bloom_extract.frag.spv`, `bloom_blur.frag.spv`, `tonemap.frag.spv` | HDR bloom·ACES tonemap 후처리 패스 (5-D4) |

하나라도 비어 있으면 Engine을 만들기 전에 오류를 로그로 남기고 종료합니다.
셰이더 SPIR-V 배열은 `Engine::create()`가 끝날 때까지만 유효하면 됩니다.
각 패스가 생성자에서 셰이더 모듈을 만들고 파이프라인을 만든 뒤 모듈을 해제합니다.

---

## 4. Renderer 생성 순서

Renderer 생성자는 멤버 초기화 목록에서 먼저 RHI 자원 일부와 패스 객체를 만들고, 생성자 본문에서 나머지를 마저 준비합니다.
순서를 요약하면 다음과 같습니다.

### 4.1 멤버 초기화 단계

1. **texture descriptor 자원**
   - base color 텍스처용 set layout
   - descriptor pool (`maxSets = 256`, `combinedImageSamplers = 256`)
   - 공유 `baseColorSampler` (Linear/Linear/Linear, Repeat)
2. **IBLProbe** (5-D1, 5-D3)
   - `desc.ibl` 설정으로 persistent 큐브맵·LUT 이미지·뷰, set 5/sky set 0 layout·set, 세 compute 파이프라인 생성 (해제된 IBL이면 1x1 zero 자원)
   - 픽셀 데이터 생성·업로드는 하지 않는다 — 첫 프레임 그래프의 GPU IBL 패스가 1회 기록하므로 `sampler created` 뒤 수 초 정지가 없다
   - 큐브맵·LUT·descriptor는 생성 시 1회만 만들고 프레임 중 재생성하지 않음
3. **PostProcessPass** (5-D4)
   - 후처리 on이면 `bloomExtract`·`bloomBlur`·`tonemap` graphics 파이프라인 3종과 Linear/ClampToEdge sampler 생성
   - frame slot별 descriptor set(단일/이중 샘플러 layout) 할당. HDR·bloom 중간 텍스처는 그래프 transient 자원으로 만듦
   - 후처리 off이거나 셰이더가 없으면 비활성 상태로 두고 기존 출력 경로를 유지
4. **EnvironmentPass**
   - swapchain 색 형식과 씬 중간 색 형식(후처리 on이면 HDR, 아니면 offscreen 회피 형식)에 대한 procedural sky·cubemap sky·grid 파이프라인 생성
   - cubemap sky 파이프라인은 `iblProbe_.skyCubemapLayout()`을 받아 만듦
   - grid uniform buffer·descriptor set 16슬롯 생성과 매핑
5. **ShadowPass**
   - `shadowEnabled`가 켜져 있으면 그림자 맵 image, 부착물 view, 샘플링 view, 비교 샘플러, 깊이 전용 파이프라인 생성
   - 꺼져 있으면 자원을 만들지 않고 비활성 상태로 둠
6. **offscreen 형식·플래그**
   - `sceneColorFormatFor(desc)` (후처리 on이면 HDR, 아니면 offscreen 형식)
   - `offscreen_ = desc.offscreenEnabled`
7. **TransientPool**
   - 실제 이미지 생성·파괴를 Renderer의 RHI 호출로 주입하는 팩토리와 함께 생성
8. **InstanceUploader**
   - 아직 슬롯 버퍼는 만들지 않고 디바이스 참조만 보관
9. **MeshUploader·TextureUploader·UploadQueue**
   - 각각 업로드 예산과 texture descriptor layout·pool·sampler, 비동기 업로드 큐를 받아 생성
10. **Phase 5 경로**
    - `BindlessHeap`/`BindlessMaterialSet`(bindless on) 또는 per-texture descriptor pool·layout(bindless off)
    - `IndirectDrawPath`·`IndirectGpuWriter`(CPU 간접·GPU 컬링·다중 간접 슬롯)
    - `ComputeQueue`·`ComputePass`(후처리 gain compute), `UploadQueue`(전용 transfer 폴백 포함)

### 4.2 생성자 본문

1. `createWhiteTexture()`로 1x1 흰색 sRGB 텍스처를 만들어 `TextureRegistry`에 등록합니다.
   — 텍스처 없는 오브젝트의 binding filler입니다.
2. `createShadowDescriptors()`로 set 2 layout·pool·16슬롯을 만듭니다.
   - 각 슬롯에 `ShadowParams` uniform buffer(112바이트)와 매핑 주소를 준비합니다.
   - 그림자 패스가 켜져 있으면 `ShadowPass`의 샘플링 view와 샘플러를 binding에 기록합니다.
   - 꺼져 있으면 1×1 fallback 깊이 image·view·비교 샘플러를 만들고 이를 binding에 기록합니다.
   - 초기 `ShadowParams`는 광원 행렬 0, texel 크기 1, bias 상수, PCF/활성 플래그를 채워 복사합니다.
3. `desc.instancingEnabled`가 켜져 있으면 `instanceUploader_.reserveAll(kInstanceUploadInitialCapacity = 16)`으로 16개 슬롯 버퍼를 미리 할당합니다.
   — 렌더 루프 중 첫 할당이 dzn 장치 손실을 일으키는 문제를 피하기 위해서입니다.
4. `ScenePass`를 생성합니다.
   - 정점·프래그먼트·인스턴스·간접 셰이더의 SPIR-V 계약을 검증합니다 (set 5 IBL 샘플러 계약 포함).
   - frame uniform set layout·pool·16슬롯을 만듭니다.
   - 그림자 set 2, 후처리 gain set 3, 다중 간접 오브젝트 레코드 set 4, IBL set 5 layout을 pipeline layout에 연결합니다.
   - swapchain/offscreen 색 형식별로 단위 삼각형·메시·인스턴스·간접 파이프라인을 미리 만듭니다.
   - 공유 단위 삼각형 정점 버퍼를 만듭니다.
5. bindless on이면 `BindlessMaterialSet`과 fallback texture/material 슬롯을 준비하고, off이면 per-texture descriptor pool을 TextureUploader에 연결합니다.
6. `IndirectGpuWriter`의 오브젝트 레코드 layout을 ScenePass pipeline layout에 연결하고, GPU 컬링·다중 간접·검증 모드의 활성 상태를 시작 로그에 남깁니다.

이 시점에는 아직 프레임을 그리지 않았고, 이후 `ScenePass::record()`에서 파이프라인을 새로 만들지 않는 상태가 됩니다.

---

## 5. AssetLoader와 로딩 worker

Renderer 생성 뒤 Engine 생성자는 `AssetLoader`를 만듭니다.

- `AssetManager` (CPU 요청·데이터 소유)
- `MaterialRegistry` (CPU 재질 서술)
- `AsyncAssetLoader` — 별도 `StdThreadSource`와 전용 `Scheduler`를 가진 로딩 worker, 완료 이벤트 큐와 `Dispatcher`

`AssetLoaderDesc`에는 `contentRoot`, `loadWorkerCount`, `transformEnabled`, `uploadBytesPerFrame`가 들어갑니다.
`AssetLoader::start()`가 로딩 worker를 시작하고, Engine은 첫 씬 세대를 `setSceneGeneration(sceneGeneration_)`으로 전달합니다.
세대를 전달하지 않으면 첫 씬의 Scene 소유 완료가 stale로 폐기되므로 생성 직후 반드시 설정합니다.

프레임 컬링용 `Scheduler`는 이미 `desc.workerCount`로 시작되어 있고, 로딩 worker는 이와 분리되어 있습니다.
그래서 긴 파싱이 컬링의 `waitIdle()`을 막지 않습니다.
자세한 흐름은 [async-asset-loading.md](async-asset-loading.md)에 있습니다.

---

## 6. FrameLoop와 지연 파괴 연결

`FrameLoop::create()`는 다음을 만듭니다.

- 공유 깊이 이미지와 view (`D32SFloatS8Uint`, swapchain 크기)
- swapchain 이미지 수만큼 프레임 레인
  - command buffer와 encoder
  - fence, acquire semaphore, present semaphore
  - GPU timestamp query pool (frame begin/end, shadow begin/end 4개)
  - 슬롯별 pending sample

그리고 `renderer_->setResourceDeletion(&frameLoop_->deletion())`로 Renderer가 씬 소유 GPU 자원을 마지막 사용 프레임 뒤로 미뤄 파괴할 수 있게 합니다.
`FrameLoop`의 콜백은 `Engine::recordFrame`을 부르는 람다이며, 콜백 등록 시점에는 실행되지 않습니다.

---

## 7. 멀티패스 지원 확인

Engine 생성자는 Renderer를 만들기 전에 `swapchain_->supportsTransferDst()`를 확인합니다.

- 요청한 `multipass`가 켜져 있는데 surface가 `TransferDst`를 지원하지 않으면 경고를 남기고 직접 그리기 경로를 유지합니다.
- 지원하면 `RendererDesc::offscreenEnabled = true`로 전달합니다.
- 실제 offscreen 여부는 Renderer 생성 시 `offscreen_`이 되고, `record()`에서 `context.colorImage` 유효성까지 확인해 결정됩니다.

### 7.1 장치 기능 탐지 (5-A0)

Device 생성 직후 `VulkanDevice`가 `DeviceFeatures`를 한 번 조회해 캐시합니다.
Engine 생성자는 `device features: ...` 로그로 판정을 남기고,
`Engine::deviceFeatures()`로 같은 값을 앱에 노출합니다.
Sandbox의 `--feature-report PATH`는 이 값을 JSON으로 쓰고 장면을 만들기 전에 종료합니다.
벤치마크 JSON의 `device` 객체와 `deviceFeatures` 문자열도 같은 판정을 씁니다.

---

## 8. 초기화 후반: 카메라와 입력

Engine 생성자는 마지막에 카메라와 입력 상태를 준비합니다.

- swapchain extent로 카메라 aspect를 맞춥니다.
- `cachedView_`, `cachedProjection_`, `cachedFrustum_`을 계산해 둡니다 (`--camera off` 경로용).
- 환경 상태(`skyboxMode_`, `gridEnabled_`, `environmentPreset_`, `gridScale_`)를 기능 설정에서 복사합니다. `--ibl off`인데 `cubemap` skybox가 요청되면 경고를 남기고 `procedural`로 폴백합니다.
- `features.cameraControl && features.cameraEnabled`이면 `CameraController`를 만듭니다.
  - 이동 속도와 회전 감도는 CLI 옵션을 따릅니다.
  - 팬 감도는 기본 상수입니다.
- 마지막으로 적용된 기능 설정을 `features: ...` 로그로 남깁니다.

카메라와 입력의 실제 사용 흐름은 [camera-and-input.md](camera-and-input.md)에 있습니다.

---

## 9. 컴포넌트 설명

| 컴포넌트 | 설명 |
|---|---|
| **StdThreadSource** | 실제 `std::thread`를 만들어 worker에 넘김. 테스트용 `FakeThreadSource`와 교체 가능 |
| **Scheduler** | `WorkerPool`을 소유하고 라운드 로빈 제출·`waitIdle()`을 제공. `workerCount=0`이면 `hardware_concurrency()` 사용 |
| **Instance / Surface / Device** | Vulkan 사용 시작점, 창과 화면 표시 경로 연결, 논리 장치 |
| **DeviceFeatures** | 선택 기능 비트·descriptor 한계·큐 패밀리 판정과 폴백 키 (5-A0) |
| **Swapchain** | 표시 이미지 관리. 요청 present mode를 지원하지 않으면 FIFO로 폴백하고 경고를 남김 |
| **FrameLoop** | 깊이 이미지, 프레임 레인별 command buffer·encoder·fence·semaphore·timestamp pool 관리 |
| **Renderer** | 렌더 그래프 패스·descriptor·sampler·그림자 자원·IBL 환경 맵·transient 풀·인스턴스 슬롯·GPU registry 소유 |
| **IBLProbe** | persistent IBL 큐브맵·BRDF LUT 자원, set 5·cubemap sky set 0 descriptor, GPU IBL 생성 파이프라인 소유 |
| **ScenePass** | 셰이더 계약 검증(IBL set 5 포함), 프레임 uniform 슬롯, 파이프라인 캐시, 단위 삼각형 버퍼 소유 |
| **ComputePass** | 프레임 슬롯별 후처리 gain 이미지를 compute로 생성하는 파이프라인과 descriptor 소유 (5-C3) |
| **PostProcessPass** | HDR bloom 추출·blur·ACES tonemap 파이프라인과 프레임 슬롯 descriptor 소유 (5-D4) |
| **IndirectGpuWriter / IndirectDrawPath** | CPU 간접 인수·GPU 컬링·다중 간접 슬롯과 오브젝트 레코드 layout 소유 (5-B~C6) |
| **BindlessHeap / BindlessMaterialSet** | bindless 인덱스 풀과 set 1 texture/material 배열·재질 UBO 소유 (5-A) |
| **EnvironmentPass** | 형식별 procedural/cubemap sky·grid 파이프라인과 grid uniform 16슬롯 소유 |
| **ShadowPass** | 그림자 맵·두 view·비교 샘플러·깊이 파이프라인 소유 |
| **AssetLoader** | `AssetManager`·`MaterialRegistry`·`AsyncAssetLoader`를 묶어 요청·업로드·게시 담당 |

---

## 10. 참고 사항

- `record` 람다는 등록할 때 실행되지 않습니다. `FrameLoop::frame()`이 나중에 호출합니다.
- 캡처한 Renderer·World·DrawList 포인터는 객체를 복사하지 않으므로 참조 대상은 프레임 루프보다 오래 살아야 합니다.
- Engine 멤버 선언 순서가 생성·파괴 순서의 기준이며, 파괴는 역순으로 진행됩니다.
  전체 자원 해제 순서는 [lifecycle.md](lifecycle.md)에 있습니다.
