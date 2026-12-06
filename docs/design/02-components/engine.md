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
- 각 객체는 변환 행렬, 색상, 메시 핸들을 가집니다.

---

## 3. 수명 주기 (초기화 → 실행 → 종료)

### 초기화

```text
1. Window 생성 (운영체제 창)
2. Scheduler 생성 (잡 스케줄러, worker 스레드 준비)
3. Vulkan Instance → Surface → Device → Swapchain 생성
4. Renderer 생성 (파이프라인, 업로더 준비)
5. Scheduler 시작 (worker 스레드 기동)
6. FrameLoop 생성 (프레임 자원 준비)
7. World에 객체 추가 (buildWorld 또는 --mesh로 메시 요청)
8. run() 시작
```

### 실행

`run()`은 다음과 같은 루프를 돌립니다.

```text
while (창이 닫히지 않음) {
    1. 이벤트 처리 (pollEvents)
    2. 프레임 루프 실행 (frame())
       - 이전 프레임의 GPU 작업 완료 대기 (fence)
       - 스와프체인 이미지 획득
       - 명령 버퍼 기록 (썰링, 그리기)
       - GPU 제출 (submit)
       - 화면에 표시 (present)
    3. 주기적으로 성능 요약 로그 출력
}
```

### 종료

소멸자에서 다음 순서로 자원을 해제합니다.

```text
1. 로딩 worker 중지 (AsyncMeshLoader stop/join)
2. 실행 중인 pending 메시 요청 정리 (unload)
3. FrameLoop 해제 (fence 대기, waitIdle, 프레임 자원 해제)
4. Scheduler 중지 및 종료 대기 (stop/join)
5. Renderer 해제 (GPU 메시, 파이프라인, 버퍼 해제)
6. Swapchain 해제
7. Device 해제
8. Surface 해제
9. Instance 해제
10. Window 해제
```

**중요**: FrameLoop가 먼저 해제되어야 합니다. FrameLoop에 등록된 람다가 Renderer와 World를 참조하므로, Renderer보다 먼저 사라져야 dangling 참조를 방지할 수 있습니다.

---

## 4. 메시 요청과 처리 (2-A6, 2-A7 관련)

Engine은 비동기 메시 로딩을 지원합니다.

```text
1. 사용자가 --mesh 경로로 메시 요청
2. Engine::requestMesh() → AsyncMeshLoader::request()
   - 핸들 반환 (즉시, 파싱 대기 안 함)
   - PendingMesh에 요청 시각 타이머 등록
3. worker 스레드가 파일 읽기 + glTF 파싱
4. 완료 이벤트가 메인 스레드로 전달
5. pumpAssets()에서 처리:
   - 성공: CpuMesh → GPU 업로드 → World에 게시 → CPU 사본 해제 (unload)
   - 실패: Failed 상태로 기록 → unload → 기존 씬 유지
6. 프레임 종료
```

2-A7에서는 실패 시에도 기존에 그려지던 메시가 계속 유지되고, 종료 시 모든 자원이 정리되는 것을 검증합니다.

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
