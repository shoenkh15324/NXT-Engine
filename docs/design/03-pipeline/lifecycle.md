# 리사이즈와 종료 시퀀스

창 크기 변경과 엔진 종료 시 Phase 4·5 자원까지 어떤 순서로 해제하는지 설명합니다.

---

## 1. 리사이즈

창 크기가 바뀌면 `Engine::pumpFrame()`이 크기 불일치를 감지해 `FrameLoop::recreate()`를 호출하고, 이어서 카메라 aspect를 갱신합니다.

```mermaid
sequenceDiagram
    participant Engine
    participant FrameRunner as FrameLoop
    participant Device
    participant Swap as Swapchain
    Engine->>FrameRunner: recreate(windowExtent)
    FrameRunner->>FrameRunner: waitAllFences()
    FrameRunner->>Device: waitIdle()
    FrameRunner->>FrameRunner: deletion.flush()
    FrameRunner->>FrameRunner: destroyFrames()
    Note over FrameRunner: encoder(Framebuffer/RenderPass) → timestamp pool → semaphore → fence → command buffer
    FrameRunner->>FrameRunner: destroyDepthTarget() — View → Image
    FrameRunner->>Swap: recreate(extent)
    Swap->>Swap: surface 조건 조회, 새 swapchain 생성
    Swap->>Swap: 이전 이미지 뷰 해제 후 새 이미지 뷰 생성
    Swap->>Swap: 이전 swapchain 해제
    FrameRunner->>FrameRunner: createDepthTarget()
    FrameRunner->>FrameRunner: createFrames()
    Engine->>Engine: updateCameraAspect()
```

Submit fence 대기만으로는 present 완료까지 보장되지 않으므로 재생성 전에 `device.waitIdle()`도 수행합니다.
Framebuffer가 image view를 참조하므로 프레임 자원을 먼저 없애고 image view를 나중에 없앱니다.
이미지 개수가 같아도 프레임 레인을 다시 만드는 이유는 present 실패 시 신호가 소비되지 않은 semaphore를 물려받지 않기 위해서입니다.

### 1.1 Renderer 자원과 리사이즈

리사이즈는 FrameLoop의 부착물과 레인만 다시 만듭니다.
Renderer의 파이프라인은 화면 크기가 아니라 부착물 **형식**에 의존하므로 다시 만들지 않습니다.
그래서 리사이즈 중 파이프라인 생성(`pipelineCreates`)이 늘지 않습니다.

각 Renderer 자원은 다음처럼 유지됩니다.

- **그림자 맵·파이프라인·descriptor**: 해상도와 형식이 고정이라 그대로 유지합니다.
- **인스턴스 슬롯 버퍼**: 프레임 레인 수나 화면 크기와 무관하므로 유지합니다.
- **TransientPool**: 새 extent의 transient `sceneColor`는 새 키로 한 번 할당합니다. 이전 extent 키의 캐시 항목은 바로 파괴하지 않고 풀에 남겨 두었다가 Renderer 종료 시 `destroyAll()`로 해제합니다.
- **ScenePass frame uniform·EnvironmentPass grid uniform 슬롯**: 고정 16슬롯이라 유지합니다.

크기가 0이면 `VulkanSwapchain::recreate()`는 이전 swapchain을 유지하고 반환합니다.
바깥 `FrameLoop::recreate()`는 계속 `createDepthTarget()`과 `createFrames()`를 호출하므로, 전체 재생성이 중단되는 것으로 해석하면 안 됩니다.

---

## 2. 종료

종료는 `Engine::~Engine()`에서 다음 순서로 진행합니다.

```mermaid
flowchart TD
    A["1. AssetLoader::shutdown()"] --> A1["로딩 worker stop/join"]
    A1 --> A2["pending 텍스처 예약 GPU 슬롯 destroyTexture + CPU unload"]
    A2 --> A3["pending 메시 CPU unload"]
    A3 --> A4["AssetManager 통계 0 assert·로그"]
    A4 --> B["2. FrameLoop 해제"]
    B --> B1["waitAllFences + Device waitIdle"]
    B1 --> B2["capture buffer 해제, deletion.flush()"]
    B2 --> B3["프레임 자원·깊이 View/Image 해제"]
    B3 --> C["3. Scheduler stop + join"]
    C --> D["4. Renderer 해제"]
    D --> D1["MeshRegistry clear — count=0, gpuBytes=0 assert·로그"]
    D1 --> D2["TextureRegistry clear — set을 pool로 반환 후 view/image 해제, count/reserved=0 assert"]
    D2 --> D3["InstanceUploader destroy — 매핑 해제·슬롯 버퍼 해제"]
    D3 --> D4["ShadowPass destroy — pipeline·sampler·view 2개·image"]
    D4 --> D5["ScenePass destroy — 단위 삼각형 버퍼·파이프라인·frame uniform pool/buffers/layout"]
    D5 --> D6["TransientPool destroyAll — transient view/image 해제"]
    D6 --> D7["texture pool → set layout → sampler 해제"]
    D7 --> D8["shadowParams pool → uniform buffers → layout → fallback sampler/view/image"]
    D8 --> D9["EnvironmentPass 소멸 — sky/grid 파이프라인·grid uniform pool/buffers/layout"]
    D9 --> E["5. Swapchain → Device → Surface → Instance → Window"]
```

### 2.1 AssetLoader를 먼저 정리하는 이유

AssetLoader는 Renderer가 살아 있을 때 예약 GPU 텍스처 슬롯을 `destroyTexture()`로 정리해야 합니다.
로딩 worker가 아직 실행 중이면 결과가 AssetManager나 Renderer를 건드릴 수 있으므로 먼저 stop/join합니다.
그 뒤 pending 텍스처·메시의 CPU 요청을 unload하고, `AssetManager`의 살아 있는 요청·CPU 데이터 통계가 모두 0인지 확인합니다.

### 2.2 FrameLoop를 Renderer보다 먼저 정리하는 이유

FrameLoop가 fence를 기다리고 `device.waitIdle()`을 마쳐야 GPU가 모든 Renderer 자원 사용을 끝냈다고 말할 수 있습니다.
FrameLoop의 지연 파괴 목록(`deletion_.flush()`)도 이때 비웁니다.
FrameLoop 콜백은 Engine과 Renderer를 참조하므로, 콜백을 소유한 FrameLoop를 Renderer보다 오래 두지 않습니다.

### 2.3 Scheduler를 Renderer보다 오래 두는 이유

`Renderer::cull()`이 마지막 프레임에서 제출한 컬링 잡이 worker 큐에 남아 있을 수 있습니다.
`Scheduler::stop()`과 `join()`이 끝날 때까지 Renderer의 `chunkLists_`와 World가 유효해야 합니다.
그래서 Scheduler를 Renderer보다 먼저 완전히 종료하되 Renderer는 그 뒤에 파괴합니다.

### 2.4 Renderer 내부 해제 순서의 원칙

Renderer 소멸자는 다음 원칙을 지킵니다.

1. **GPU 사용이 끝난 뒤**: FrameLoop가 이미 fence와 `waitIdle()`을 마친 상태여야 합니다.
2. **set layout 참조 순서**: 파이프라인 layout이 descriptor set layout을 참조하므로 파이프라인을 set layout보다 먼저 해제합니다.
3. **descriptor set과 texture**: texture descriptor set은 texture보다 오래 살 수 없으므로 `TextureRegistry::clear()`가 set을 먼저 pool로 돌려주고 view·image를 해제합니다.
4. **pool·layout·sampler**: 모든 set이 반환된 뒤에 descriptor pool, set layout, sampler를 해제합니다.
5. **상시 매핑 버퍼**: `InstanceUploader` 슬롯, ScenePass frame uniform buffer, ShadowPass params buffer, EnvironmentPass grid uniform buffer는 매핑을 먼저 풀고 버퍼를 해제합니다.
6. **Registry 잔여 검사**: mesh·texture registry가 0인지 assert와 로그로 확인해 GPU 자원 소유자가 남지 않았는지 검증합니다.

Phase 4에서 추가된 자원의 해제 순서는 다음과 같습니다.

| 자원 | 소유자 | 해제 위치 |
|---|---|---|
| 그림자 맵 image·view 2개·sampler·pipeline | `ShadowPass` | Renderer 소멸 시 shadowPass destroy |
| 그림자 set 2 layout·pool·uniform buffer·fallback depth | `Renderer` | Renderer 소멸 시 texture 자원 뒤 |
| sky·grid pipeline·grid uniform 16슬롯 | `EnvironmentPass` | Renderer 멤버 소멸 |
| transient `sceneColor` 캐시 | `TransientPool` | Renderer 소멸 시 `destroyAll()` |
| 인스턴스 슬롯 16개 버퍼 | `InstanceUploader` | Renderer 소멸 시 `destroy()` |
| ScenePass 파이프라인 최대 8개·단위 삼각형 버퍼·frame uniform 16슬롯 | `ScenePass` | Renderer 소멸 시 `pass_->destroy()` |
| IBL irradiance·pre-filtered cubemap·BRDF LUT, sampler, set 5·스카이 set 0 layout/set, 세 compute 파이프라인 | `IBLProbe` | Renderer 소멸 시 ScenePass·EnvironmentPass 파이프라인을 해제한 뒤 `iblProbe_.destroy()` |

Phase 5에서 추가된 자원의 해제 순서는 다음과 같습니다.

| 자원 | 소유자 | 해제 위치 |
|---|---|---|
| bindless 힙과 texture/material descriptor set | `BindlessHeap`, `BindlessMaterialSet`, `TextureUploader` | texture registry 정리 뒤 `bindlessHeap_.clear()`, 파이프라인 해제 뒤 `textureUploader_`·`bindlessMaterialSet_` reset |
| per-texture descriptor pool·layout | `Renderer` | material set reset 뒤 pool→layout 순으로 해제 |
| 간접 경로 CPU/GPU 버퍼 | `IndirectDrawPath` | Renderer 소멸 초반 `indirectPath_.destroy()` |
| GPU 컬링·다중 간접 writer 슬롯과 오브젝트 레코드 layout | `IndirectGpuWriter` | ScenePass 파이프라인 해제 뒤 `indirectGpuWriter_.destroy()` |
| 업로드 큐·비동기 compute 큐의 staging·command buffer·fence·query | `UploadQueue`, `ComputeQueue` | 파이프라인 해제 전 `uploadQueue_.destroy()`, `computeQueue_.destroy()` |
| ComputePass·PostProcessPass 파이프라인과 descriptor | `ComputePass`, `PostProcessPass` | 해당 패스 `destroy()` |
| transient `hdrScene`·bloom·sceneColor 캐시 | `TransientPool` | 마지막에 `transientPool_.destroyAll()` |

5-D1의 IBL 자원은 `ScenePass`·`EnvironmentPass`의 pipeline layout이 set layout을 참조하므로 패스 파이프라인을 먼저 해제한 뒤 `IBLProbe::destroy()`로 정리합니다. 큐브맵·BRDF LUT·descriptor set은 생성 시 한 번만 만들고 프레임 중에는 재생성하지 않습니다. 픽셀 데이터는 첫 프레임 그래프의 GPU IBL 패스가 1회 기록합니다 (5-D3).

Phase 4·5 유지보수 게이트에서 300프레임 수명 stress와 scene 전환·종료 반복 뒤 위 자원 수·바이트가 기대 상태로 돌아오는지 검증했습니다.
자세한 결과는 [phase5-d6.md](../../benchmarks/phase5/phase5-d6.md)와 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md)에 있습니다.

---

## 3. 핵심 코드

- [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) — `~Engine()`
- [`src/nxt/engine/frame/frame_loop.cpp`](../../../src/nxt/engine/frame/frame_loop.cpp) — `recreate()`, `~FrameLoop()`
- [`src/nxt/renderer/renderer.cpp`](../../../src/nxt/renderer/renderer.cpp) — `~Renderer()`
- [`src/nxt/renderer/passes/shadow/shadow_pass.cpp`](../../../src/nxt/renderer/passes/shadow/shadow_pass.cpp) — `destroy()`
- [`src/nxt/renderer/passes/environment/environment_pass.cpp`](../../../src/nxt/renderer/passes/environment/environment_pass.cpp) — `destroy()`
- [`src/nxt/renderer/ibl/ibl_probe.cpp`](../../../src/nxt/renderer/ibl/ibl_probe.cpp) — `destroy()` (패스 파이프라인 해제 뒤)
- [`src/nxt/renderer/passes/scene/scene_pass.cpp`](../../../src/nxt/renderer/passes/scene/scene_pass.cpp) — `destroy()`
- [`src/nxt/renderer/upload/instance_upload.cpp`](../../../src/nxt/renderer/upload/instance_upload.cpp) — `destroy()`
- [`src/nxt/renderer/graph/transient_pool.cpp`](../../../src/nxt/renderer/graph/transient_pool.cpp) — `destroyAll()`
