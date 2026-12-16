# 엔진 초기화 시퀀스

Sandbox의 초기화부터 서브시스템 조립까지의 흐름을 설명합니다.

---

## 1. 전체 호출 관계

```mermaid
flowchart TD
    A["main()"] --> A1["셰이더 SPIR-V 파일 읽기"]
    A --> B["Engine::create()"]
    B --> B1["Window 생성"]
    B --> B2["Engine 생성자"]
    B2 --> B2a["StdThreadSource 생성"]
    B2 --> B2b["Scheduler(worker 수, 큐 용량) 생성"]
    B2 --> B2c["Instance → Surface → Device → Swapchain 생성"]
    B2 --> B2d["Renderer(device, scheduler, ...) 생성 → sampler·descriptor layout/pool → ScenePass(셰이더 검증·파이프라인 캐시) → 1x1 흰색 텍스처"]
    B2 --> B2e["Scheduler::start(threadSource) - worker 스레드 시작"]
    B2 --> B2e1["AsyncAssetLoader 생성·start() - 로딩 전용 worker 시작"]
    B2 --> B2f["FrameLoop 생성 및 recordFrame 콜백 등록"]
    A --> C["씬 구성: addObject(메시 없음) 또는 requestMesh(glTF) → 변환·경계·색상 저장"]
    A --> D["Engine::run()"]
    D --> D1["pumpFrame() 반복"]
    A --> E["Engine 소멸 및 자원 해제"]

    classDef root fill:#e1f5fe,stroke:#01579b
    classDef node fill:#e8f5e9,stroke:#1b5e20
    class A root
    class A1,B,B1,B2,B2a,B2b,B2c,B2d,B2e,B2e1,B2f,C,D,D1,E node
```

핵심 코드: [`apps/sandbox/main.cpp`](../../../apps/sandbox/main.cpp), [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp).

---

## 2. 초기화 시퀀스 다이어그램

```mermaid
sequenceDiagram
    participant Main as main
    participant Engine
    participant Window
    participant RHI
    participant Renderer
    participant Pass as ScenePass
    participant FrameRunner as FrameLoop
    participant Jobs as Scheduler
    Main->>Main: loadSpirv(vertex, fragment)
    Main->>Engine: Engine::create(desc)
    Engine->>Window: createWindow(desc.window)
    Window-->>Engine: Window
    Engine->>Engine: Engine(desc, window)
    Engine->>Engine: StdThreadSource 생성 (threadSource_)
    Engine->>Jobs: Scheduler(workerCount, 64) 생성 (scheduler_)
    Engine->>RHI: Instance::create()
    Engine->>RHI: instance.createSurface(window.native())
    Engine->>RHI: instance.createDevice(surface)
    Note over RHI: GPU와 graphics·present 지원 큐 패밀리 선택
    Engine->>RHI: Swapchain::create(device, surface)
    Engine->>Renderer: Renderer(device, scheduler, RendererDesc)
    Renderer->>RHI: createDescriptorSetLayout(base color set 0)
    Renderer->>RHI: createDescriptorPool(256 sets)
    Renderer->>RHI: createSampler(base color)
    Renderer->>Pass: 멤버 pass_ 생성 (set layout 전달)
    Pass->>Pass: 셰이더 계약 검증, 파이프라인 캐시 생성 및 단위 삼각형 폴백 버퍼 생성
    Renderer->>Renderer: createWhiteTexture() - 1x1 binding filler
    Engine->>Jobs: scheduler_.start(threadSource_)  ← worker 스레드 시작
    Engine->>FrameRunner: FrameLoop::create(device, swapchain, recordFrame 콜백)
    FrameRunner->>FrameRunner: createDepthTarget()
    FrameRunner->>FrameRunner: createFrames()
    Engine-->>Main: Engine
    Main->>Main: buildDemoWorld / buildMeshWorld / buildBenchmarkWorld(engine)
    Main->>Engine: run()
```

---

## 3. 컴포넌트 설명

| 컴포넌트 | 설명 |
|---|---|
| **StdThreadSource** | 실제 `std::thread`를 만들어 worker에 넘김. 테스트용 `FakeThreadSource`와 교체 가능. |
| **Scheduler** | `WorkerPool`을 소유하고 라운드 로빈 제출·`waitIdle()`을 제공. `workerCount=0`이면 `hardware_concurrency()`(0→1 보정)를 사용. |
| **Instance** | Vulkan 사용의 시작점. |
| **Surface** | 운영체제 창과 Vulkan의 화면 표시 경로를 연결. |
| **Device** | 선택한 GPU를 사용하기 위한 논리 장치. |
| **Swapchain** | 표시할 이미지들을 관리. |
| **FrameLoop** | 공유 깊이 이미지와 프레임 슬롯별 command buffer, encoder, fence, acquire semaphore, timestamp query pool을 준비. Present용 semaphore는 Swapchain 이미지별로 사용. |
| **Sampler · descriptor** | base color 텍스처용 set layout·pool·sampler를 Renderer가 만들고, 텍스처 없는 오브젝트를 위한 1x1 흰색 binding filler를 미리 등록. |

---

## 4. 참고 사항

- `record` 람다는 등록할 때 실행되지 않습니다.
  `FrameLoop::frame()`이 나중에 호출합니다.
- 캡처한 Renderer·World·DrawList 포인터는 객체를 복사하지 않으므로, 참조 대상은 프레임 루프보다 오래 살아야 합니다.