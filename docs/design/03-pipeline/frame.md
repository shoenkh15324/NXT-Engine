# 프레임 처리 시퀀스

한 프레임이 어떻게 처리되는지 설명합니다.
이벤트 처리부터 명령 기록, 제출, 표시까지의 흐름입니다.

---

## 1. 프레임 루프

```mermaid
flowchart TD
    A["run()에서 pumpFrame() 반복"] --> B["1. Window::pollEvents() - 창 이벤트 처리"]
    B --> C["2. Window::isOpen() - 창이 닫혔는지 확인"]
    C --> D["3. 이벤트 소비 - 잡 완료 대기 후 핸들러 실행"]
    D --> E["4. 에셋 펌프 - 완료된 로딩을 GPU에 올리고 World에 게시"]
    E --> F["5. 최소화(크기 0)면 쉬고 Skipped"]
    F --> G["6. 창 크기 변경 시 recreate() + 카메라 종횡비 갱신"]
    G --> H["7. handleFrameInput() - 환경 단축키, 캡처 토글, 선택, Free Fly 이동"]
    H --> I["8. FrameLoop::frame() - 한 프레임 명령 기록·제출·표시"]
    I --> J["9. OutOfDate면 recreate() 후 Skipped"]
    J --> K["10. 주기적으로 logFrameSummary() - 성능 요약 로그"]
    K --> A

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,B,C,D,E,F,G,H,I,J,K step
```

`pumpFrame()`은 `Presented` · `Skipped` · `WindowClosed`를 돌려줍니다.
- `run()`은 `WindowClosed`에서 끝납니다.
- `Skipped`는 최소화 상태이거나 swapchain이 낡아 이번 프레임을 건너뛸 때입니다.
- `runBenchmark(warmup, frames)`는 `Presented`만 세어 정해진 프레임 뒤에 스스로 끝납니다.

---

## 2. 한 프레임 명령 기록과 제출

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop
    participant RHI
    participant Swap as Swapchain
    participant Record as recordFrame 콜백
    participant Queue as GPU 큐 및 표시 경로
    FrameRunner->>RHI: waitFence(fences["frameIndex"])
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
        FrameRunner->>Record: recordFrame(encoder, FrameTarget)
        Record-->>FrameRunner: draw call 수
        opt 캡처 예약됨
            FrameRunner->>FrameRunner: recordCapture(encoder, imageIndex, frameIndex)
        end
        FrameRunner->>RHI: 종료 GPU timestamp 명령 기록
        FrameRunner->>RHI: endCommandBuffer()
        FrameRunner->>RHI: resetFence()
        FrameRunner->>RHI: submit(commandBuffer, wait, signal, fence)
        FrameRunner->>Queue: queue.submit()
        FrameRunner->>FrameRunner: profiler.endFrame()
        FrameRunner->>Swap: present(imageIndex, signalSemaphore)
        Swap->>Queue: presentKHR()
        Swap-->>FrameRunner: 표시 요청 결과
        FrameRunner->>FrameRunner: storePendingSample()
        FrameRunner->>FrameRunner: frameIndex를 다음 슬롯으로 이동
        Note over FrameRunner: 결과에 따라 Presented 또는 OutOfDate 반환
    end
```

GPU timestamp 명령은 timestamp query pool 지원 시에만 기록합니다.

프레임 슬롯의 fence는 처음부터 신호된 상태로 생성되므로 첫 프레임의 대기도 진행할 수 있습니다.

Acquire와 present의 결과 처리는 다음처럼 다르다.
그 밖의 오류는 `VK_CHECK`로 처리한다.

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

Acquire 반환은 이미지 인덱스를 얻었다는 뜻이다.
이미지 사용 가능 시점은 semaphore가 연결한다.
`submit()`과 `present()`의 성공 반환은 GPU 작업이나 실제 화면 표시가 끝났다는 뜻이 아니다.
Fence는 present 완료를 보장하지 않는다.

`recordFrame` 콜백은 Phase 4부터 카메라 계산, 컬링, 배칭, 인스턴스 업로드, 렌더 그래프 패스 기록을 거칩니다.
전체 순서는 [rendering.md](rendering.md)와 [engine-overview.md](engine-overview.md)에 있고, 각 단계는 [render-graph.md](render-graph.md), [batching-instancing.md](batching-instancing.md), [passes/](passes/) 문서로 이어집니다.
입력이 카메라·환경 상태로 바뀌어 `recordFrame`에 들어오는 과정은 [camera-and-input.md](camera-and-input.md)를 보세요.

---

## 3. present mode와 VSync

엔진은 프레임 속도를 60fps로 제한하는 별도 sleep이나 카운터를 두지 않습니다.
프레임 간격은 GPU 작업과 present 동작이 결정합니다.

샌드박스의 `--present` 기본값은 `fifo`입니다.
FIFO는 VSync처럼 디스플레이 주사율에 맞춰 present를 제한하므로, 60Hz 환경에서는 보통 60fps 상한이 걸립니다.
`--present immediate`를 주면 주사율 제한을 피할 수 있지만, surface와 드라이버가 immediate를 지원해야 합니다.

드라이버가 요청한 present mode를 지원하지 않으면 `choosePresentMode()`가 경고를 남기고 FIFO로 폴백합니다.
WSLg의 dzn 드라이버는 immediate를 지원하지 않아, `--present immediate`를 요청해도 로그에 아래처럼 남고 FIFO로 동작합니다.

```text
present mode not supported, falling back to fifo, requested=Immediate
swapchain created: images=4 extent=1280x720 format=B8G8R8A8Srgb present=Fifo
```

그래서 WSL 환경에서 60fps 근처로 맞춰지는 것은 엔진의 하드코딩된 제한이 아니라 FIFO(VSync) 폴백 때문입니다.
벤치마크에서는 `cpu record`, `gpu frame`, `p50/p95`를 보고, `fps`는 참고값으로 봅니다.

핵심 코드: [`src/nxt/engine/frame/frame_loop.cpp`](../../../src/nxt/engine/frame/frame_loop.cpp), [`src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp`](../../../src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp), [`src/nxt/graphics/backends/vulkan/frame/vulkan_swapchain.cpp`](../../../src/nxt/graphics/backends/vulkan/frame/vulkan_swapchain.cpp), [`apps/sandbox/options.cpp`](../../../apps/sandbox/options.cpp).