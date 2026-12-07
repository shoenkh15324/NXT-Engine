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
| **텍스처 요청** | `createTextureFromGltf()`로 base color 텍스처를 동기 디코딩·업로드 |
| **애셋 처리** | `pumpAssets()`로 완료된 메시 결과를 CPU·GPU에 반영 |
| **자원 해제** | 소멸자에서 모든 서브시스템을 역순으로 해제 |

---

## 2. 핵심 클래스

### Engine
- `src/nxt/engine/engine.hpp`, `engine.cpp`
- 모든 서브시스템을 소유하고 수명(생명주기)을 관리합니다.
- `create()`로 생성하고, 소멸자로 역순 해제합니다.

### FrameLoop
- `src/nxt/engine/frame_loop.cpp`, `frame_loop.hpp`
- 한 프레임을 구성하는 자원들(command buffer, fence, semaphore 등)을 관리합니다.
- `frame()`을 호출하면 한 프레임의 명령 기록과 제출, 표시를 수행합니다.

### World
- `src/nxt/renderer/world/world.hpp`, `world.cpp`
- 월드 객체(WorldObject)들을 보관합니다.
- 각 객체는 변환 행렬, 색상, 메시 핸들, 텍스처 핸들을 가집니다.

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
    A["1. 로딩 worker 중지 (AsyncMeshLoader stop/join)"] --> B["2. pending 메시 요청 정리 (unload)"]
    B --> C["3. FrameLoop 해제 (fence 대기, waitIdle)"]
    C --> D["4. Scheduler 중지 및 종료 대기 (stop/join)"]
    D --> E["5. Renderer 해제 (GPU 메시, 파이프라인, 버퍼 해제)"]
    E --> F["6. Swapchain 해제"]
    F --> G["7. Device 해제"]
    G --> H["8. Surface 해제"]
    H --> I["9. Instance 해제"]
    I --> J["10. Window 해제"]

    classDef step fill:#fff3e0,stroke:#e65100
    class A,B,C,D,E,F,G,H,I,J step
```

**중요**: FrameLoop가 먼저 해제되어야 합니다. FrameLoop에 등록된 람다가 Renderer와 World를 참조하므로, Renderer보다 먼저 사라져야 dangling 참조를 방지할 수 있습니다.

---

## 4. 메시 요청과 처리 (2-A6, 2-A7 관련)

Engine은 비동기 메시 로딩을 지원합니다.

```mermaid
flowchart TD
    A["1. 사용자가 --mesh 경로로 메시 요청"] --> B["2. Engine::requestMesh() → AsyncMeshLoader::request()"]
    B --> B1["핸들 반환 - 즉시, 파싱 대기 안 함"]
    B --> B2["PendingMesh에 요청 시각 타이머 등록"]
    B1 --> C["3. worker 스레드가 파일 읽기 + glTF 파싱"]
    B2 --> C
    C --> D["4. 완료 이벤트가 메인 스레드로 전달"]
    D --> E["5. pumpAssets()에서 처리"]
    E --> E1["성공: CpuMesh → GPU 업로드 → World에 게시 → CPU 사본 해제 (unload)"]
    E --> E2["실패: Failed 상태로 기록 → unload → 기존 씬 유지"]
    E1 --> F["6. 프레임 종료"]
    E2 --> F

    classDef step fill:#e8f5e9,stroke:#1b5e20
    class A,B,B1,B2,C,D,E,E1,E2,F step
```

2-A7에서는 실패 시에도 기존에 그려지던 메시가 계속 유지되고, 종료 시 모든 자원이 정리되는 것을 검증합니다.

---

## 4.1 텍스처 요청과 처리 (2-B3)

2-B3의 base color 텍스처는 메시와 달리 **동기** 경로입니다. 첫 프레임 전에
`createTextureFromGltf()`를 호출하면 디코딩과 GPU 업로드가 그 호출 안에서 끝납니다.

```mermaid
flowchart TD
    A["1. 앱이 --texture 경로로 요청"] --> B["2. Engine::createTextureFromGltf()"]
    B --> C["3. assets::gltf::loadGltfTexture() - 디코딩"]
    C --> D{"성공?"}
    D -->|"예"| E["4. TexturePixelFormat → RHI format"]
    E --> F["5. Renderer::createTexture() - 업로드 + descriptor set"]
    F --> G["6. TextureHandle 반환 → WorldObject.texture"]
    D -->|"no_texture_reference"| H["INFO 로그 + 무효 핸들"]
    D -->|"실패"| I["ERROR 로그 + 무효 핸들"]
    H --> J["7. baseColorFactor 단색 경로"]
    I --> J

    classDef step fill:#e1f5fe,stroke:#01579b
    classDef fail fill:#ffebee,stroke:#b71c1c
    class A,B,C,D,E,F,G step
    class H,I,J fail
```

- `no_texture_reference`는 실패가 아니므로 INFO/WARN만 남기고 단색으로 그립니다.
- 실제 디코딩·업로드 실패만 ERROR로 남기며, 메시와 기존 씬은 바뀌지 않습니다.
- 비동기 텍스처 로딩은 2-B4에서 측정한 뒤 확장할 범위입니다.

---

## 5. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/engine/engine.hpp` | Engine 클래스 선언 |
| `src/nxt/engine/engine.cpp` | Engine 구현 |
| `src/nxt/engine/frame_loop.hpp` | FrameLoop 클래스 선언 |
| `src/nxt/engine/frame_loop.cpp` | FrameLoop 구현 |
| `src/nxt/renderer/world/world.hpp` | World 클래스 선언 |
| `src/nxt/renderer/world/world.cpp` | World 구현 |