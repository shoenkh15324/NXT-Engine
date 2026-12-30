# 잡 런타임 상세

잡 시스템의 내부 동작과 병렬 컬링 흐름을 상세히 설명합니다.

---

## 1. 아키텍처 개요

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
    Note over Scheduler: 프레임마다 recordFrame()의 컬링에서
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

---

## 2. 핵심 컴포넌트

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

---

## 3. 병렬 컬링 흐름 (1-B8)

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

- **청크 분할**: `parallelForChunkCount(workers, items) = min(items, max(workers,1) × 4)`.
  나머지는 앞쪽 청크에 분배.
- **False Sharing 방지**: `struct alignas(64) DrawListChunk { DrawList list; }` — 인접 청크의 `vector` 헤더가 같은 캐시 라인을 쓰지 않게 함.
- **슬롯 재사용**: `Renderer::chunkLists_`는 프레임 간 유지.
  `chunks.resize(chunkCount)`만 늘리고 줄이지 않음.
  capacity가 누적돼 할당 제거.
- **순서 보존**: 청크는 월드 순서의 연속 구간.
  병합 시 `chunk 0 → chunk 1 → ...` 순서로 합치므로 draw 순서 = 월드 순서.

### 3.1 컬링 이후의 메인 스레드 작업

컬링은 worker에서 병렬로 돌지만, 그 뒤 렌더링 준비와 기록은 메인 스레드에서 순서대로 진행됩니다.

| 단계 | 실행 스레드 | 설명 |
|---|---|---|
| `Renderer::cull()` 청크 검사 | 프레임 worker | 청크마다 AABB-프러스텀 검사, 청크별 `DrawListChunk` 작성 |
| 청크 합치기 | 메인 스레드 | `waitIdle()` 뒤 청크 순서대로 `DrawList`에 병합, 월드 순서 유지 |
| `buildBatches()` | 메인 스레드 | visible 목록을 `BatchList`로 묶음. 현재 병렬화하지 않음 |
| `FrameContext` 구성 | 메인 스레드 | 방향광 뷰 공간 변환, 환경·배치·카메라 정보 채움 |
| `InstanceUploader::upload()` | 메인 스레드 | 프레임 슬롯에 인스턴스 데이터 memcpy |
| `RenderGraph` 선언·컴파일 | 메인 스레드 | 패스 의존성 정렬, 배리어·수명 계획 |
| 패스 기록과 제출 | 메인 스레드 | `CommandEncoder`에 명령 기록 후 submit |

컬링 worker의 수는 `Scheduler`가 정하고, 청크 수는 `min(items, max(workers,1) × 4)`입니다.
컬링은 `batch`, `graph`, `record`처럼 렌더링 준비 비용을 별도 Profiler 구간으로 남겨, 병렬 컬링 뒤 어느 단계가 병목인지 로그에서 구분할 수 있습니다.

로딩 worker는 프레임용 `Scheduler`와 **별도 `Scheduler`** 를 씁니다.
로딩 파싱이 길어져도 프레임 컬링의 `waitIdle()`을 막지 않게 하기 위해서입니다.
로딩 완료는 `EventQueue`를 거쳐 메인 스레드의 `AssetLoader::pump()`에서 소비됩니다.

---

## 4. 계약과 불변식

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

---

## 5. 검증 (1-B9)

- **결정적 테스트** (`FakeThreadSource`): 3워커 라운드로빈, 가득 찬 큐 stop 후 드레인 — 스레드 없이 통과
- **100회 스트레스** (실제 스레드): 스케줄러 배치, 단일 워커 FIFO, `parallelFor` 커버리지, SPSC 용량 1~64, 렌더러 컬링 100회 동등성
- **ThreadSanitizer**: `gcc-tsan` 프리셋 (`setarch -R` 필요), `nxt::` 코드에서 레이스 0건
- 테스트 라벨 분리: `default`(기본, `setarch` 불필요) / `stress,tsan`(스트레스, `setarch` 필요)

핵심 코드: [`src/nxt/core/jobs/scheduler.hpp`](../../../src/nxt/core/jobs/scheduler.hpp), [`src/nxt/core/jobs/scheduler.cpp`](../../../src/nxt/core/jobs/scheduler.cpp), [`src/nxt/core/jobs/worker.hpp`](../../../src/nxt/core/jobs/worker.hpp), [`src/nxt/core/jobs/worker.cpp`](../../../src/nxt/core/jobs/worker.cpp), [`src/nxt/core/jobs/job.hpp`](../../../src/nxt/core/jobs/job.hpp), [`src/nxt/core/jobs/job_counter.hpp`](../../../src/nxt/core/jobs/job_counter.hpp), [`src/nxt/core/jobs/thread_source.hpp`](../../../src/nxt/core/jobs/thread_source.hpp), [`src/nxt/core/jobs/std_thread_source.hpp`](../../../src/nxt/core/jobs/std_thread_source.hpp), [`src/nxt/core/jobs/parallel.hpp`](../../../src/nxt/core/jobs/parallel.hpp), [`src/nxt/renderer/scene/draw_list.cpp`](../../../src/nxt/renderer/scene/draw_list.cpp), [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp).

관련 문서: [batching-instancing.md](batching-instancing.md), [render-graph.md](render-graph.md), [async-asset-loading.md](async-asset-loading.md).
