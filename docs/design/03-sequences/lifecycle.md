# 리사이즈와 종료 시퀀스

창 크기 변경과 엔진 종료 시 자원을 어떻게 해제하는지 설명합니다.

---

## 1. 리사이즈

창 크기가 바뀌면 `FrameLoop::recreate()`가 호출됩니다.

```mermaid
sequenceDiagram
    participant Engine
    participant FrameRunner as FrameLoop
    participant Device
    participant Swap as Swapchain
    Engine->>FrameRunner: recreate()
    FrameRunner->>FrameRunner: waitAllFences()
    FrameRunner->>Device: waitIdle()
    FrameRunner->>FrameRunner: deletion.flush()
    FrameRunner->>FrameRunner: destroyFrames()
    Note over FrameRunner: Encoder의 Framebuffer·RenderPass를 먼저 해제
    FrameRunner->>FrameRunner: destroyDepthTarget() - View → Image → Memory
    FrameRunner->>Swap: recreate()
    Swap->>Swap: Surface 조건 조회 후 새 Swapchain 생성
    Swap->>Swap: 이전 이미지 뷰 해제 후 새 이미지 뷰 생성
    Swap->>Swap: 이전 Swapchain 해제
    FrameRunner->>FrameRunner: createDepthTarget()
    FrameRunner->>FrameRunner: createFrames()
```

Submit fence 대기만으로는 present 완료까지 보장되지 않으므로, 재생성 전에 `waitIdle()`도 수행합니다.
Framebuffer가 ImageView를 참조하므로 프레임 자원을 먼저 없애고 이미지 뷰를 나중에 없앱니다.

크기가 0이면 `VulkanSwapchain::recreate()`는 이전 Swapchain을 유지하고 반환합니다.
바깥 `FrameLoop::recreate()`는 계속 `createDepthTarget()`과 `createFrames()`를 호출하므로, 전체 재생성이 중단되는 것으로 해석하면 안 됩니다.

---

## 2. 종료

종료는 `Engine::~Engine()`에서 다음 순서로 진행합니다.

```mermaid
flowchart TD
    A["1. 로딩 worker 중지 (AsyncAssetLoader stop/join)"] --> B["2. pending 메시·텍스처 요청 정리 (unload)"]
    B --> B1["텍스처 예약 핸들은 destroyTexture()로 파괴"]
    B1 --> C["3. FrameLoop 해제"]
    C --> C1["모든 submit fence 대기 + Device waitIdle"]
    C --> C2["지연 삭제 목록 처리"]
    C --> C3["프레임 자원 해제"]
    C --> C4["깊이 View / Image / Memory 해제"]
    C --> D["4. Scheduler::stop() - worker에 종료 요청"]
    D --> E["5. Scheduler::join() - worker 스레드 join (큐 드레인 포함)"]
    E --> F["6. Renderer 해제"]
    F --> F1["2-A7: MeshRegistry clear 후 count=0, gpuBytes=0 assert·로그"]
    F --> F2["TextureRegistry clear - descriptor set 반환 후 image view·image 해제, reserved=0 assert"]
    F --> F3["ScenePass::destroy() - 파이프라인 캐시·정점 버퍼 해제"]
    F --> F4["descriptor pool → set layout → sampler 순서로 해제"]
    F --> G["7. Swapchain 해제"]
    G --> H["8. Device 해제"]
    H --> I["9. Surface 해제"]
    I --> J["10. Instance 해제"]
    J --> K["11. Window 해제"]

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,B,B1,C,C1,C2,C3,C4,D,E,F,F1,F2,G,H,I,J,K step
```

**중요**: FrameLoop가 먼저 해제되어야 합니다.
FrameLoop에 등록된 람다가 Renderer·World를 참조하므로, Renderer보다 먼저 사라져야 dangling 참조를 방지할 수 있습니다.

Scheduler는 Renderer보다 오래 살아야 합니다.
`Renderer::cull()`이 마지막 프레임에서 제출한 잡이 worker 큐에 남아 있을 수 있고, `join()`이 끝날 때까지 `Renderer::chunkLists_`가 유효해야 하기 때문입니다.

GPU 사용 종료를 확인한 뒤 각 자원을 해제하는 것이 공통 원칙입니다.

2-B의 descriptor는 다음 순서를 지켜야 합니다.

- pipeline layout이 descriptor set layout을 참조하므로 pipeline을 set layout보다 먼저 해제합니다.
- descriptor set은 텍스처보다 오래 살 수 없으므로 `TextureRegistry::clear()`에서 set을 먼저 pool로 돌려줍니다.
- pool·set layout·sampler는 모든 set이 반환된 뒤에 해제합니다.
  sampler는 마지막입니다.

핵심 코드: [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) (`~Engine()`).