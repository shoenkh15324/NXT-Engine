# NXT Engine 실행 시퀀스

현재 Sandbox의 초기화부터 프레임 처리, 정점 데이터 전달, 성능 측정, 종료까지의 실행 흐름을 정리한다.
다이어그램의 `RHI` 호출은 내부에서 Vulkan 백엔드로 연결된다.

## 목차

### 1단계: 시스템 개요
- [1. 전체 호출 관계](#1-전체-호출-관계) — main부터 종료까지 전체 흐름
- [2. 엔진 초기화](#2-엔진-초기화) — 잡 런타임 포함 서브시스템 조립 순서

### 2단계: 렌더링 파이프라인
- [3. 정점 버퍼와 파이프라인 준비](#3-정점-버퍼와-파이프라인-준비) — TrianglePass 초기화
- [4. 이벤트 처리와 프레임 진입](#4-이벤트-처리와-프레임-진입) — pollEvents → frame()
- [5. 한 프레임의 명령 기록과 제출](#5-한-프레임의-명령-기록과-제출) — acquire → record → submit → present
- [6. 컬링과 물체별 그리기 명령](#6-컬링과-물체별-그리기-명령) — **병렬 컬링 상세 포함**
- [7. 이미지와 Render Pass 준비](#7-이미지와-render-pass-준비) — 깊이 이미지, Framebuffer, RenderPass

### 3단계: 성능 측정과 생명주기
- [8. 프레임 성능 표본 수집](#8-프레임-성능-표본-수집) — Profiler, FrameStats, p50/p95
- [9. 리사이즈와 종료](#9-리사이즈와-종료) — recreate, 역순 해제, Scheduler stop/join

### 4단계: 잡 런타임 심화
- [10. 잡 런타임과 병렬 컬링 상세](#10-잡-런타임과-병렬-컬링-상세)
  - [10.1 아키텍처 개요](#101-아키텍처-개요) — Scheduler→WorkerPool→Worker→JobCounter 시퀀스
  - [10.2 핵심 컴포넌트](#102-핵심-컴포넌트) — 9개 컴포넌트 표와 스레드 안전성
  - [10.3 병렬 컬링 흐름 (1-B8)](#103-병렬-컬링-흐름-1-b8) — parallelFor→chunk→병합
  - [10.4 계약과 불변식](#104-계약과-불변식) — 8개 불변식 검증 위치
  - [10.5 검증 (1-B9)](#105-검증-1-b9) — 결정적/스트레스/TSan 결과

---

## 1. 전체 호출 관계

```text
main()
  ├─ 셰이더 SPIR-V 파일 읽기
  ├─ Engine::create()
  │   ├─ Window 생성
  │   └─ Engine 생성자
  │       ├─ StdThreadSource 생성
  │       ├─ Scheduler(worker 수, 큐 용량) 생성
  │       ├─ Instance → Surface → Device → Swapchain 생성
  │       ├─ Renderer(device, scheduler, ...) 생성 → TrianglePass 생성자
  │       ├─ Scheduler::start(threadSource)  ← worker 스레드 시작
  │       └─ FrameLoop 생성 및 record 람다 등록
  ├─ buildWorld() → WorldObject들의 변환·경계·색상 저장
  ├─ Engine::run()
  │   └─ pumpFrame() 반복
  │       └─ FrameLoop::frame()
  │           └─ record_ 람다
  │               ├─ Renderer::cull(world, frustum, culling, drawList)  ← 병렬 컬링
  │               │   └─ parallelFor(scheduler, ...) → 각 worker 청크 처리
  │               └─ Renderer::record()
  │                   └─ TrianglePass::record()
  └─ Engine 소멸 및 자원 해제
  │   ├─ FrameLoop 해제 (fence 대기, waitIdle)
  │   ├─ Scheduler::stop() → Scheduler::join()  ← worker 스레드 종료
  │   ├─ Renderer 해제
  │   └─ ... (Vulkan 자원 역순 해제)
```

핵심 코드: [main.cpp](../../apps/sandbox/main.cpp), [engine.cpp](../../src/nxt/engine/engine.cpp).

## 2. 엔진 초기화

```mermaid
sequenceDiagram
    participant Main as main
    participant Engine
    participant Window
    participant RHI
    participant Renderer
    participant Pass as TrianglePass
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
    Engine->>Renderer: Renderer(device, scheduler, formats, shaders)
    Renderer->>Pass: 멤버 pass_ 생성
    Pass->>Pass: 파이프라인 생성 및 createUnitTriangle()
    Engine->>Jobs: scheduler_.start(threadSource_)  ← worker 스레드 시작
    Engine->>FrameRunner: FrameLoop::create(device, swapchain, record 람다)
    FrameRunner->>FrameRunner: createDepthTarget()
    FrameRunner->>FrameRunner: createFrames()
    Engine-->>Main: Engine
    Main->>Main: buildWorld(engine.world(), objectCount)
    Main->>Engine: run()
```

- `StdThreadSource`: 실제 `std::thread`를 만들어 worker에 넘긴다. 테스트용 `FakeThreadSource`와 교체 가능.
- `Scheduler`: `WorkerPool`을 소유하고 라운드 로빈 제출·`waitIdle()`을 제공한다. `workerCount=0`이면 `hardware_concurrency()`(0→1 보정)를 쓴다.
- `Instance`: Vulkan 사용의 시작점이다.
- `Surface`: 운영체제 창과 Vulkan의 화면 표시 경로를 연결한다.
- `Device`: 선택한 GPU를 사용하기 위한 논리 장치다.
- `Swapchain`: 표시할 이미지들을 관리한다.
- `FrameLoop`: 공유 깊이 이미지와 프레임 슬롯별 command buffer, encoder, fence, acquire semaphore, timestamp query pool을 준비한다. Present용 semaphore는 Swapchain 이미지별로 사용한다.

`record` 람다는 등록할 때 실행되지 않는다. `FrameLoop::frame()`이 나중에 호출한다.
캡처한 Renderer·World·DrawList 포인터는 객체를 복사하지 않으므로, 참조 대상은 프레임 루프보다 오래 살아야 한다.

## 3. 정점 버퍼와 파이프라인 준비

```mermaid
sequenceDiagram
    participant Pass as TrianglePass 생성자
    participant RHI
    participant Memory as 버퍼 메모리
    Pass->>RHI: createShader(vertex), createShader(fragment)
    Pass->>Pass: VertexLayout과 GraphicsPipelineDesc 구성
    Pass->>RHI: createGraphicsPipeline(desc)
    Note over RHI: 셰이더·정점 입력·깊이 테스트·push constant 범위 설정
    RHI-->>Pass: pipeline
    Pass->>RHI: destroyShader(vertex), destroyShader(fragment)
    Pass->>Pass: createUnitTriangle()
    Pass->>RHI: createBuffer(size, Vertex)
    RHI->>RHI: Buffer 생성 → 메모리 요구 사항 조회
    RHI->>Memory: 메모리 할당 및 bindBufferMemory
    RHI-->>Pass: BufferAllocation(buffer, memory)
    Pass->>RHI: mapMemory(memory)
    RHI-->>Pass: destination 포인터
    Pass->>Memory: memcpy(destination, kUnitTriangleVertices, size)
    Pass->>RHI: unmapMemory(memory)
```

원본 삼각형은 `(-0.5, -0.5, 0)`, `(0.5, -0.5, 0)`, `(0, 0.5, 0)`의 정점 3개다.
모든 물체가 이 버퍼를 공유하며, 초기화 시 한 번 데이터를 복사한다.

| 설정 | 역할 |
|---|---|
| Vertex buffer binding | 읽을 버퍼를 연결하는 번호 |
| stride | 다음 정점으로 이동할 바이트 수인 `sizeof(MeshVertex)` |
| offset | 정점 구조체에서 `position`이 시작하는 위치 |
| format | 위치를 float 3개로 읽도록 지정 |
| location 0 | 읽은 위치를 셰이더의 `inPosition`에 연결 |

`mapMemory()`는 버퍼 메모리에 CPU가 접근할 주소를 반환한다.
`setVertexBuffer()`는 명령 기록 시 GPU가 읽을 버퍼를 지정한다. 두 작업은 다르다.

핵심 코드: [triangle_pass.cpp](../../src/nxt/renderer/passes/triangle_pass.cpp),
[vulkan_buffer.cpp](../../src/nxt/graphics/backends/vulkan/resource/vulkan_buffer.cpp),
[vulkan_pipeline.cpp](../../src/nxt/graphics/backends/vulkan/resource/vulkan_pipeline.cpp).

## 4. 이벤트 처리와 프레임 진입

```mermaid
sequenceDiagram
    participant Engine
    participant Window
    participant OS as Windows
    participant FrameRunner as FrameLoop
    loop run에서 pumpFrame 반복
        Engine->>Window: pollEvents()
        loop 대기 중인 메시지 처리
            Window->>OS: PeekMessageW(PM_REMOVE)
            Window->>OS: TranslateMessage / DispatchMessageW
            OS->>OS: 등록된 DefWindowProcW로 기본 처리
        end
        Engine->>Window: isOpen(), width(), height()
        alt 창 닫힘
            Note over Engine: PumpResult::WindowClosed 반환, run 루프 종료
        else 최소화로 크기가 0
            Note over Engine: 16ms 대기 후 Skipped 반환, 렌더링 생략
        else 렌더링 가능
            opt 창 크기와 Swapchain 크기가 다름
                Engine->>FrameRunner: recreate()
            end
            Engine->>FrameRunner: frame()
            FrameRunner-->>Engine: Presented 또는 OutOfDate
            opt OutOfDate 반환
                Engine->>FrameRunner: recreate()
            end
        end
    end
```

`pollEvents()`는 메시지가 없으면 기다리지 않는다.
현재 창의 메시지 처리 함수는 `DefWindowProcW`이며, 닫기 등 Windows 기본 동작을 처리한다.
게임 입력을 엔진 동작으로 연결하는 사용자 정의 WndProc은 현재 이 경로에 없다.

`pumpFrame()`은 `Presented` · `Skipped` · `WindowClosed`를 돌려준다. `run()`은
`WindowClosed`에서 끝나고, `runBenchmark(warmup, frames)`는 `Presented`만 세어 정해진
프레임 뒤에 스스로 끝난다 (1-D2).

핵심 코드: [engine.cpp](../../src/nxt/engine/engine.cpp),
[win32_window.cpp](../../src/nxt/platform/backends/windows/win32_window.cpp).

## 5. 한 프레임의 명령 기록과 제출

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop
    participant RHI
    participant Swap as Swapchain
    participant Record as 등록된 record 람다
    participant Queue as GPU 큐 및 표시 경로
    FrameRunner->>RHI: waitFence(fences[frameIndex])
    RHI-->>FrameRunner: 이 슬롯의 이전 제출 완료
    FrameRunner->>FrameRunner: deletion.collect(frameIndex)
    FrameRunner->>FrameRunner: completePendingSample(frameIndex)
    FrameRunner->>Swap: acquireNextImage(acquireSemaphore)
    Swap-->>FrameRunner: optional imageIndex
    alt 이미지 획득 불가
        Note over FrameRunner: fence 초기화 없이 OutOfDate 반환
    else 이미지 인덱스 획득
        FrameRunner->>RHI: beginCommandBuffer()
        FrameRunner->>RHI: 시작 GPU timestamp 명령 기록
        FrameRunner->>FrameRunner: profiler.beginFrame()
        FrameRunner->>Record: record_(encoder, FrameTarget)
        Record-->>FrameRunner: draw call 수
        FrameRunner->>RHI: 종료 GPU timestamp 명령 기록
        FrameRunner->>RHI: endCommandBuffer()
        FrameRunner->>RHI: resetFence()
        FrameRunner->>RHI: submit(commandBuffer, wait, signal, fence)
        RHI->>Queue: queue.submit()
        FrameRunner->>FrameRunner: profiler.endFrame()
        FrameRunner->>Swap: present(imageIndex, signalSemaphore)
        Swap->>Queue: presentKHR()
        Swap-->>FrameRunner: 표시 요청 결과
        FrameRunner->>FrameRunner: storePendingSample()
        FrameRunner->>FrameRunner: frameIndex를 다음 슬롯으로 이동
        Note over FrameRunner: 결과에 따라 Presented 또는 OutOfDate 반환
    end
```

GPU timestamp 명령은 timestamp query pool 지원 시에만 기록한다.
프레임 슬롯의 fence는 처음부터 신호된 상태로 생성되므로 첫 프레임의 대기도 진행할 수 있다.

Acquire와 present의 결과 처리는 다음처럼 다르다. 그 밖의 오류는 `VK_CHECK`로 처리한다.

| 결과 | acquireNextImage | present |
|---|---|---|
| Success | 이미지 인덱스 반환 | true 반환 |
| OutOfDate | nullopt 반환, 제출 없이 프레임 종료 | false 반환, 이미 제출했으므로 다음 슬롯으로 이동 |
| Suboptimal | 경고 후 이미지 인덱스 반환, 렌더링 계속 | false 반환, 다음 슬롯으로 이동하고 재생성 요청 |

| 인덱스 | 의미 |
|---|---|
| `frameIndex` | CPU가 재사용할 프레임 자원 묶음의 번호 |
| `imageIndex` | acquire가 선택한 Swapchain 이미지 번호 |

두 인덱스는 같은 값이라고 가정하면 안 된다.
Acquire semaphore는 프레임 슬롯별, present가 기다릴 semaphore는 Swapchain 이미지별로 선택한다.

| 동기화 객체 | 신호 | 대기 |
|---|---|---|
| Acquire semaphore | 획득한 이미지가 사용 가능해짐 | submit의 색상 출력 단계 |
| Render 완료 semaphore | 제출한 렌더링 작업 완료 | present |
| Fence | 제출한 작업 완료 | CPU의 프레임 슬롯 재사용 |

Acquire 반환은 이미지 인덱스를 얻었다는 뜻이다. 이미지 사용 가능 시점은 semaphore가 연결한다.
`submit()`과 `present()`의 성공 반환은 GPU 작업이나 실제 화면 표시가 끝났다는 뜻이 아니다.
Fence는 present 완료를 보장하지 않는다.

핵심 코드: [frame_loop.cpp](../../src/nxt/engine/frame_loop.cpp),
[vulkan_command_buffer.cpp](../../src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp),
[vulkan_swapchain.cpp](../../src/nxt/graphics/backends/vulkan/frame/vulkan_swapchain.cpp).

## 6. 컬링과 물체별 그리기 명령

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop
    participant Record as record 람다
    participant World
    participant Renderer
    participant Jobs as Scheduler/Worker
    participant Pass as TrianglePass
    participant Encoder as CommandEncoder
    FrameRunner->>Record: record_(encoder, FrameTarget)
    Record->>Renderer: cull(world, frustum, culling, drawList)  ← 병렬 컬링 진입점
    Renderer->>Jobs: parallelFor(scheduler, 0, world.size(), chunkFn)
    Note over Jobs: worker 수 × 4 청크 상한으로 분할
    par 각 worker (청크마다)
        Jobs->>Worker: 잡 제출 (begin, end 범위)
        Worker->>World: 해당 범위 AABB-프러스텀 교차 검사
        Worker->>Worker: 보이는 포인터를 DrawListChunk에 push_back
    end
    Jobs->>Renderer: waitIdle()  ← 모든 청크 완료 대기
    Renderer->>Renderer: 청크 순서대로 DrawList에 병합 (월드 순서 보존)
    Record->>Renderer: record(encoder, FrameContext, world)
    Renderer->>Pass: record(encoder, RenderPassDesc, drawList)
    Pass->>Encoder: beginRenderPass(target)
    opt 그릴 물체가 있음
        Pass->>Encoder: setPipeline / setViewport / setScissor
        Pass->>Encoder: setVertexBuffer(공유 삼각형 버퍼)
        loop 물체마다
            Pass->>Encoder: pushConstants(변환 행렬, 색상)
            Pass->>Encoder: draw(3, 1, 0, 0)
        end
    end
    Pass->>Encoder: endRenderPass()
    Pass-->>Renderer: 명령 기록 완료
    Renderer-->>Record: drawList의 물체 수
    Record-->>FrameRunner: draw call 수
```

`FrameTarget`은 프레임 루프가 호출 시 만들어 넘기는 출력 대상 정보다.
람다는 이를 `FrameContext`로 옮기고 DrawList를 추가해 Renderer에 전달한다.
물체가 없어도 패스는 열고 닫아 화면을 초기화한다.

**병렬 컬링(1-B8)**:
- `Renderer::cull()`이 `Scheduler`를 통해 `parallelFor`로 청크를 worker에 제출한다.
- 각 worker는 자기 청크만 훑고 `DrawListChunk`(64바이트 정렬, 캐시 라인 분리)에 쓴다.
- `waitIdle()`로 모든 청크 완료를 기다린 뒤, 청크 순서(=월드 순서)로 `DrawList`에 병합한다.
- 컬링이 꺼져 있으면(`cullingEnabled=false`) 교차 검사 없이 모든 오브젝트를 담는다.
- 결과는 순차 `buildDrawList()`와 draw 순서·개수까지 같다.

명령 기록과 GPU 실행은 서로 다른 시점이다. 다음 데이터 흐름은 submit 후 GPU가 실행한다.

```text
정점 버퍼 → 위치 속성 location 0 → triangle.vert의 inPosition
WorldObject.transform → pushConstants → object.transform
WorldObject.color     → pushConstants → object.color

triangle.vert
  gl_Position = object.transform * vec4(inPosition, 1.0)
  fragColor = object.color.rgb
       ↓ 정점 처리·클리핑·래스터화 및 보간
triangle.frag
  outColor = vec4(fragColor, 1.0)
       ↓ 색상 출력
색상 이미지에 결과 기록
```

이 그림은 데이터 전달 관계를 나타낸다. 깊이 테스트는 파이프라인에서 활성화돼 있으며,
fragment 셰이더의 색상 출력만으로 모든 fragment가 실제 색상 이미지에 기록되는 것은 아니다.

`buildWorld()`는 `translation({x, y, 0.5}) * scale(s)`를 만든다.
이는 원본 정점 배열을 행렬로 바꾸는 과정이 아니다. 좌표 `(vx, vy, vz)`에 적용하면
`(s*vx+x, s*vy+y, s*vz+0.5)`가 되는 별도의 행렬이다.
현재 데모는 카메라의 view·projection 행렬 없이 결과를 clip 공간에 직접 출력한다.

핵심 코드: [draw_list.cpp](../../src/nxt/renderer/draw_list.cpp),
[renderer.cpp](../../src/nxt/renderer/renderer.cpp),
[triangle.vert](../../shaders/triangle.vert), [triangle.frag](../../shaders/triangle.frag).

## 7. 이미지와 Render Pass 준비

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop 초기화
    participant RHI
    participant Encoder as beginRenderPass
    participant Vulkan
    FrameRunner->>RHI: createImage(깊이 형식, extent, 용도)
    RHI->>Vulkan: createImage()
    RHI->>Vulkan: getImageMemoryRequirements()
    RHI->>Vulkan: allocateMemory() / bindImageMemory()
    RHI-->>FrameRunner: ImageAllocation(image, memory)
    FrameRunner->>RHI: createImageView(image, format)
    RHI->>Vulkan: createImageView(aspect, mip, layer 범위)
    RHI-->>FrameRunner: depthView
    Note over Encoder: 매 프레임의 Render Pass 시작 시
    Encoder->>Encoder: 지난 Framebuffer 해제
    opt Render Pass가 없거나 색상·깊이 형식이 달라짐
        Encoder->>Encoder: 기존 Render Pass가 있으면 해제
        Encoder->>Vulkan: createRenderPass(colorFormat, depthFormat)
    end
    Encoder->>Vulkan: createFramebuffer(colorView, depthView, extent)
    Encoder->>Encoder: 배경색과 초기 깊이 clearValues 구성
    Encoder->>Vulkan: commandBuffer.beginRenderPass(beginInfo)
```

Swapchain의 색상 이미지는 Swapchain 경로에서 확보하고, 깊이 이미지는 `createDepthTarget()`이 별도로 만든다.
Render Pass 시작의 Vulkan 호출은 GPU 명령을 기록한다. Clear도 GPU 실행 시 수행된다.
이 경로는 같은 슬롯의 이전 제출 완료와 command buffer 초기화 이후에 진입한다.

| 객체 | 역할 |
|---|---|
| Memory | 이미지 데이터를 저장할 메모리 |
| Image | 메모리에 연결된 이미지 자원 |
| ImageView | 이미지의 형식과 aspect·밉·레이어 접근 범위를 지정 |
| RenderPass | 부착물 형식, Clear·Store, 레이아웃, Subpass 사용 규칙 |
| Framebuffer | 실제 색상·깊이 ImageView와 크기를 연결 |

색상은 Clear 후 결과를 Store하고, 최종 레이아웃을 PresentSrc로 바꾼다.
깊이는 Clear 후 패스 안에서 사용하고, 패스 종료 후 내용 보존은 요구하지 않는다.
`endRenderPass()`에서 Framebuffer를 즉시 파괴하지 않고, 다음 안전한 재사용 시점까지 유지한다.
파이프라인 생성에 쓰는 호환용 Render Pass와 명령 기록용 Render Pass는 별개 객체이며 구성이 호환돼야 한다.

핵심 코드: [vulkan_image.cpp](../../src/nxt/graphics/backends/vulkan/resource/vulkan_image.cpp),
[vulkan_command_buffer.cpp](../../src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp).

## 8. 프레임 성능 표본 수집

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop
    participant Profiler
    participant Pending as 슬롯별 임시 표본
    participant Stats as FrameStats
    participant Engine
    FrameRunner->>Profiler: beginFrame()
    FrameRunner->>Profiler: Scope로 record / cull / submit 측정
    FrameRunner->>Profiler: endFrame()
    FrameRunner->>Pending: storePendingSample(CPU, fence 대기, draw 수, 구간들)
    Note over FrameRunner,Pending: 같은 슬롯을 다시 사용할 때
    FrameRunner->>FrameRunner: waitFence() 후 GPU timestamp 읽기
    FrameRunner->>Pending: GPU 시간을 채워 표본 완성
    FrameRunner->>Stats: add(sample)
    Note over Stats: 초기 60개 표본 버림, 이후 최근 240개 보관
    Note over Engine: run에서 약 1초마다, 루프 종료 후에도 호출
    Engine->>Engine: logFrameSummary()
    Engine->>Stats: summary()
    Stats-->>Engine: p50, p95 등 FrameSummary
    Engine->>Stats: clear()
    Engine->>Engine: FrameSummary로 로그 출력
```

- CPU 시간: `frame()` 측정 시작부터 submit 반환 후 측정 시점까지다. Present 호출 시간은 제외한다.
- GPU 시간: command buffer에 기록한 시작·종료 timestamp의 차이다. 미지원 시 해당 표본에 저장된 fence 대기 시간을 근사값으로 쓰고 `gpu~`로 표시한다. 이 대기는 그 프레임의 이전 슬롯 사용을 기다린 시간이므로 실제 GPU 실행 시간과 동일하지 않다.
- `record`에는 `cull`이 포함된다. 두 구간을 합산하면 중복이다.
- `p50`은 중앙값, `p95`는 각 지표의 유효 표본을 정렬한 뒤 `ceil(0.95*m)`번째 값이다. 여기서 `m`은 해당 지표의 표본 수이며, 로그의 `n`과 다를 수 있다. GPU 시간이 0인 표본은 GPU 통계에서 제외한다.
- 로그의 `n`은 clear 이후 완료 표본 수다. 240개를 넘으면 퍼센타일은 최근 240개로 계산한다.
- `draws`는 가장 최근 표본의 draw call 수다.
- `clear()`는 표본을 비우지만 워밍업 진행 상태는 유지한다. `restart(warmup)`는 표본을
  비우고 워밍업 카운터까지 새 값으로 되돌린다 (1-D2).

종료 시 `run()`의 `logFrameSummary()`는 이미 `FrameStats`에 들어온 표본만 출력한다.
종료 직전 `pendingSamples_`에 남아 있는 표본을 추가로 완성하거나 수집하지는 않는다.
리사이즈에서도 `destroyFrames()`가 슬롯별 임시 표본을 비우므로 아직 수집되지 않은 표본은 버려진다.

벤치마크 모드는 다르다. `resetStats(warmup)`가 표본과 워밍업 상태를 새로 시작하고,
종료 직전 `flushStats()`가 남은 fence를 기다려 마지막 표본까지 넣은 뒤 `summary()`를 읽는다.

핵심 코드: [profiler.cpp](../../src/nxt/core/diagnostics/profiler.cpp),
[frame_stats.cpp](../../src/nxt/engine/frame_stats.cpp).

## 9. 리사이즈와 종료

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

Submit fence 대기만으로는 present 완료까지 보장되지 않으므로, 재생성 전에 `waitIdle()`도 수행한다.
Framebuffer가 ImageView를 참조하므로 프레임 자원을 먼저 없애고 이미지 뷰를 나중에 없앤다.
위 다이어그램은 Surface 크기가 0이 아닌 정상 재생성 경로다. 크기가 0이면
`VulkanSwapchain::recreate()`는 이전 Swapchain을 유지하고 반환한다.
바깥 `FrameLoop::recreate()`는 계속 `createDepthTarget()`과 `createFrames()`를 호출하므로,
전체 재생성이 중단되는 것으로 해석하면 안 된다.

종료는 `Engine::~Engine()`에서 다음 순서로 진행한다.

```text
FrameLoop 해제
  → 모든 submit fence 대기 + Device waitIdle
  → 지연 삭제 목록 처리
  → 프레임 자원 해제
  → 깊이 View / Image / Memory 해제
Scheduler::stop()  ← worker에 종료 요청
Scheduler::join()  ← worker 스레드 join (큐 드레인 포함)
Renderer 해제
  → TrianglePass의 정점 버퍼·메모리와 파이프라인·레이아웃 해제
Swapchain 해제
Device 해제
Surface 해제
Instance 해제
Window 해제
```

프레임 루프에 저장된 람다가 Renderer·World를 참조하므로 FrameLoop가 먼저 사라진다.
`Scheduler`는 `Renderer`보다 오래 살아야 한다 — `Renderer::cull()`이 마지막 프레임에서 제출한 잡이
worker 큐에 남아 있을 수 있고, `join()`이 끝날 때까지 `Renderer`의 `chunkLists_`가 유효해야 하기 때문이다.
GPU 사용 종료를 확인한 뒤 각 자원을 해제하는 것이 공통 원칙이다.

---

## 10. 잡 런타임과 병렬 컬링 상세

### 10.1 아키텍처 개요

```mermaid
sequenceDiagram
    participant Scheduler
    participant WorkerPool
    participant Worker0 as Worker 0
    participant WorkerN as Worker N
    participant JobCounter
    Scheduler->>WorkerPool: 생성 (worker 수, 큐 용량)
    WorkerPool->>Worker0: Worker(64) 생성 × N
    Scheduler->>WorkerPool: start(threadSource)
    WorkerPool->>Worker0: start(source) → threadSource.start(loop)
    WorkerN->>WorkerN: loop() 대기 (atomic::wait)
    Note over Scheduler: 프레임마다 record 람다에서
    Scheduler->>Scheduler: submit(job) × 청크 수
    Note over Scheduler: 1. counter_.add()  2. worker[next_].trySubmit()
    par 각 Worker
        Worker->>Worker: signal_.wait() → 깨어남
        Worker->>Worker: queue_.try_pop(job)
        Worker->>Job: job.run()
        Worker->>JobCounter: job.counter->complete()
        JobCounter->>JobCounter: fetch_sub(1) + notify_one()
    end
    Scheduler->>JobCounter: waitIdle() → wait() 블록
    JobCounter-->>Scheduler: count == 0 → 반환
    Note over Scheduler: 다음 배치 또는 stop()
    Scheduler->>WorkerPool: stop() → 모든 worker stop_.store(true)
    WorkerPool->>Worker0: stop() → signal_.notify_all()
    Worker0->>Worker0: 남은 큐 드레인 → 루프 종료
    Scheduler->>WorkerPool: join() → 모든 worker join()
```

### 10.2 핵심 컴포넌트

| 컴포넌트 | 역할 | 스레드 안전성 |
|---|---|---|
| `ThreadSource` | 스레드 생성 추상화 (`start(std::function)`) | 단일 호출자 |
| `StdThreadSource` | 실제 `std::thread` 생성 | 단일 호출자 |
| `FakeThreadSource` | body 저장만, 테스트용 결정적 실행 | 단일 호출자 |
| `Job` | `JobFunction` + `JobCounter*` (비소유) | 불변, 이동만 |
| `JobCounter` | 원자적 카운트 + mutex/condvar 대기 | add/wait: 소유자 1개, complete: 다중 |
| `SpscQueue<T>` | 단일 생산자/소비자 링 버퍼 | push: 1개, pop: 1개 스레드만 |
| `Worker` | 전용 큐 1개 소비, `atomic::wait` 시그널 | 큐: 전용, trySubmit: 생산자 1개 |
| `WorkerPool` | N개 `Worker` 수명 관리 | 소유 스레드 1개 |
| `Scheduler` | 라운드 로빈 제출, 단일 `JobCounter` 재사용 | submit/waitIdle: 소유자 1개 |
| `parallelFor` | 범위→청크 분할, `scheduler.submit`×청크, `waitIdle` | 호출자 스레드만 |

### 10.3 병렬 컬링 흐름 (1-B8)

```mermaid
sequenceDiagram
    participant Renderer
    participant Scheduler
    participant parallelFor
    participant Worker
    participant DrawListChunk
    Renderer->>Scheduler: cull(world, frustum, on, output)
    Scheduler->>parallelFor: parallelFor(scheduler, 0, N, chunkFn)
    parallelFor->>Scheduler: chunkCount = min(N, workers×4) 계산
    parallelFor->>Scheduler: submit(lambda) × chunkCount
    Note over Scheduler: counter_.add() × chunkCount, 라운드 로빈 큐 푸시
    par 각 Worker (청크 수만큼)
        Scheduler->>Worker: trySubmit(job) → 큐 푸시 + signal++
        Worker->>Worker: wait() 복귀 → pop → run
        Worker->>World: [begin, end) AABB-프러스텀 검사
        Worker->>DrawListChunk: 보이는 포인터 push_back (락 없음)
        Worker->>JobCounter: complete() → count--, 마지막이면 notify
    end
    parallelFor->>Scheduler: waitIdle() → counter.wait()
    Scheduler-->>Renderer: 반환 (모든 청크 쓰기 완료)
    Renderer->>Renderer: chunk 순서대로 DrawList에 병합
```

- **청크 분할**: `parallelForChunkCount(workers, items) = min(items, max(workers,1) × 4)`. 나머지는 앞쪽 청크에 분배.
- **False Sharing 방지**: `struct alignas(64) DrawListChunk { DrawList list; }` — 인접 청크의 `vector` 헤더가 같은 캐시 라인을 쓰지 않게 함.
- **슬롯 재사용**: `Renderer::chunkLists_`는 프레임 간 유지. `chunks.resize(chunkCount)`만 늘리고 줄이지 않음. capacity가 누적돼 할당 제거.
- **순서 보존**: 청크는 월드 순서의 연속 구간. 병합 시 `chunk 0 → chunk 1 → ...` 순서로 합치므로 draw 순서 = 월드 순서.

### 10.4 계약과 불변식

| 불변식 | 위치 | 확인 |
|---|---|---|
| 큐 용량 ≥ 1, `capacity+1` 오버플로 없음 | `SpscQueue::checkedBufferSize` | 1-B9 추가 |
| `JobCounter` 기대 완료 수가 `uint32` 초과 안 함 | `JobCounter::add` | 1-B9 추가 |
| `complete`가 제출 수 초과 안 함 | `JobCounter::complete` | 1-B2 |
| 대기 없이 카운터 파괴 안 함 | `JobCounter::~JobCounter` | 1-B2 |
| 잡은 함수·카운터 모두 보유 | `Worker::runJob` | 1-B4 |
| `stop()` 뒤 `trySubmit`/`submit` 금지 | `Worker`/`Scheduler` | 1-B4, 1-B6 |
| 제출·대기는 소유 스레드만 | `Scheduler::owner_` | 1-B6 |
| `start`→`stop`→`join` 순서 | 각 소멸자 | 1-B4~1-B6 |
| `stop()` 후에도 큐 남은 잡 실행 | `Worker::loop` | 1-B4 |

### 10.5 검증 (1-B9)

- **결정적 테스트** (`FakeThreadSource`): 3워커 라운드로빈, 가득 찬 큐 stop 후 드레인 — 스레드 없이 통과
- **100회 스트레스** (실제 스레드): 스케줄러 배치, 단일 워커 FIFO, `parallelFor` 커버리지, SPSC 용량 1~64, 렌더러 컬링 100회 동등성
- **ThreadSanitizer**: `gcc-tsan` 프리셋 (`setarch -R` 필요), `nxt::` 코드에서 레이스 0건
- 테스트 라벨 분리: `default`(기본, `setarch` 불필요) / `stress,tsan`(스트레스, `setarch` 필요)

핵심 코드: [scheduler.hpp/cpp](../../src/nxt/core/jobs/scheduler.hpp), [worker.hpp/cpp](../../src/nxt/core/jobs/worker.hpp), [parallel.hpp](../../src/nxt/core/jobs/parallel.hpp), [draw_list.cpp](../../src/nxt/renderer/draw_list.cpp), [engine.cpp](../../src/nxt/engine/engine.cpp).
