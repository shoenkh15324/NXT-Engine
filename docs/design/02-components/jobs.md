# 잡 시스템 (Jobs) 설계

잡 시스템은 여러 작업(Job)을 여러 스레드에서 병렬로 처리하는 인프라입니다.

이 문서는 Scheduler, WorkerPool, Worker, JobCounter, Job, ThreadSource가 어떤 책임을 가지는지 설명합니다.

---

## 1. 잡 시스템이 필요한 이유

메시 파일 읽기·파싱, 객체 컬링 같은 작업은 시간이 걸릴 수 있습니다.
이런 작업을 메인 스레드에서 하면 프레임이 끊기듯 멈춥니다.

그래서 이 작업들을 **별도의 워커 스레드**에서 병렬로 처리하고, 메인 스레드는 프레임을 계속 그릴 수 있도록 합니다.

---

## 2. 핵심 클래스

| 클래스 | 역할 | 파일 |
|---|---|---|
| **Scheduler** | 작업을 여러 worker에 나누어 주고, 모든 작업 완료를 기다림 | `src/nxt/core/jobs/scheduler.hpp/.cpp` |
| **WorkerPool** | 여러 Worker의 수명(생성·소멸) 관리 | `src/nxt/core/jobs/worker_pool.hpp/.cpp` |
| **Worker** | 전용 큐에서 작업을 꺼내 실행 | `src/nxt/core/jobs/worker.hpp/.cpp` |
| **JobCounter** | 몇 개의 작업이 남았는지 세고, 0이 되면 알림 | `src/nxt/core/jobs/job_counter.hpp/.cpp` |
| **Job** | 실행할 함수와 완료 카운터를 가진 작업 단위 | `src/nxt/core/jobs/job.hpp` |
| **ThreadSource** | 스레드 생성과 `join`을 추상화하는 인터페이스. 테스트에서 fake 구현으로 대체한다 | `src/nxt/core/jobs/thread_source.hpp` |
| **StdThreadSource** | `std::thread`를 사용하는 기본 ThreadSource 구현 | `src/nxt/core/jobs/std_thread_source.hpp/.cpp` |
| **parallelFor** | 범위를 청크로 나누어 병렬 처리하는 편의 함수 | `src/nxt/core/jobs/parallel.hpp` |

---

## 3. 작업 처리 흐름

```mermaid
flowchart TD
    A["1. Scheduler::submit(job) 호출"] --> A1["JobCounter에 예상 완료 수 추가 - counter_.add()"]
    A --> A2["라운드 로빈으로 다음 worker 선택"]
    A --> A3["worker의 전용 큐에 작업 푸시, 시그널 발생"]
    A3 --> B["2. Worker가 깨어남 - atomic::wait"]
    B --> B1["자신의 큐에서 작업 pop"]
    B1 --> B2["job.run() 실행"]
    B2 --> B3["JobCounter::complete() → 카운터 1 감소"]
    B3 --> B4{카운터가 0인가?}
    B4 -->|예| B5["notify_one()로 대기 중인 스레드 깨움"]
    B4 -->|아니오| B6["다음 작업 대기"]
    B5 --> C["3. Scheduler::waitIdle() 호출"]
    C --> C1["JobCounter::wait()로 카운터가 0이 될 때까지 블록"]
    C1 --> C2["모든 작업이 끝나면 반환"]
    C2 --> D["4. Scheduler::stop() → Scheduler::join()"]
    D --> D1["worker에게 종료 요청"]
    D1 --> D2["남은 큐의 작업을 모두 처리한 뒤 worker 스레드 종료"]

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,A1,A2,A3,B,B1,B2,B3,B4,B5,B6,C,C1,C2,D,D1,D2 step
```

---

## 4. 병렬 컬링 예시 (1-B8)

10만 개의 객체를 4개 워커로 컬링할 때:

```mermaid
flowchart TD
    A["1. parallelFor(scheduler, 0, 100000, chunkFn) 호출"] --> B["2. 청크 수 = min(100000, 4 workers × 4) = 16개 청크"]
    B --> C["3. 각 청크 ≈ 6,250개 객체 범위"]
    C --> D["4. 16개 작업을 4개 worker에 라운드 로빈 배분"]
    D --> E["5. 각 worker가 자기 청크의 객체들만 프러스텀 교차 검사"]
    E --> F["6. waitIdle()로 16개 청크 모두 완료 대기"]
    F --> G["7. 청크 0 → 1 → ... → 15 순서로 DrawList에 병합 - 월드 순서 보존"]

    classDef step fill:#e8f5e9,stroke:#1b5e20
    class A,B,C,D,E,F,G step
```

---

## 5. 스레드 안전성

| 컴포넌트 | 스레드 안전성 | 비고 |
|---|---|---|
| Scheduler | 소유 스레드 1개만 submit/waitIdle 호출 | submit/waitIdle은 메인 스레드에서만 |
| WorkerPool | 소유 스레드 1개 | start/stop/join만 소유 스레드 |
| Worker | 큐는 전용, trySubmit은 생산자 1개 | 다른 스레드가 큐에 직접 접근 금지 |
| JobCounter | add/wait는 소유자 1개, complete는 다중 | 원자적 연산으로 보호 |
| Job | 불변, 이동만 가능 | 복사 금지 |
| ThreadSource / StdThreadSource | 소유 스레드 1개만 `start` 호출 | `Worker`/`WorkerPool`이 생성과 종료를 위임받으며 테스트는 fake source를 사용 |

---

## 6. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/core/jobs/scheduler.hpp` | Scheduler 클래스 선언 |
| `src/nxt/core/jobs/scheduler.cpp` | Scheduler 구현 |
| `src/nxt/core/jobs/worker_pool.hpp` | WorkerPool 선언 |
| `src/nxt/core/jobs/worker_pool.cpp` | WorkerPool 구현 |
| `src/nxt/core/jobs/worker.hpp` | Worker 선언 |
| `src/nxt/core/jobs/worker.cpp` | Worker 구현 |
| `src/nxt/core/jobs/job_counter.hpp` | JobCounter 선언 |
| `src/nxt/core/jobs/job_counter.cpp` | JobCounter 구현 |
| `src/nxt/core/jobs/job.hpp` | Job·JobFunction 선언 |
| `src/nxt/core/jobs/thread_source.hpp` | Thread·ThreadSource 인터페이스 선언 |
| `src/nxt/core/jobs/std_thread_source.hpp` | StdThreadSource 선언 |
| `src/nxt/core/jobs/std_thread_source.cpp` | std::thread 기반 StdThreadSource 구현 |
| `src/nxt/core/jobs/parallel.hpp` | parallelFor 선언·구현 |