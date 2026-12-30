# 코어 (Core) 설계 — 개요

운영체제와 그래픽스를 모르는 기초 부품 모음입니다.
엔진의 나머지 계층은 이 부품 위에 얹힙니다.
잡 시스템만은 분량이 커서 [jobs.md](jobs.md)에 따로 정리했고, 이 문서는 나머지를 한눈에 묶습니다.

---

## 1. 하위 패키지

| 패키지 | 파일 | 하는 일 |
|---|---|---|
| **jobs** | `scheduler`, `worker_pool`, `worker`, `job`, `job_counter`, `thread_source`, `std_thread_source`, `parallel` | 작업을 여러 스레드에 나눠 처리합니다. 상세는 [jobs.md](jobs.md)를 참고하세요. |
| **diagnostics** | `log`, `assert`, `profiler` | 로그 출력, assert 보고, 구간·프레임 시간 측정입니다. |
| **memory** | `allocator`, `arena`, `pool` | 할당자·아레나·풀 메모리입니다. 프레임 경로에서 할당을 줄일 때 씁니다. |
| **concurrency** | `spsc_queue`, `mpsc_queue` | 스레드 사이 큐입니다. 생산자와 소비자 스레드가 다를 때 데이터를 넘깁니다. |
| **event** | `event`, `event_queue`, `dispatcher` | 이벤트 게시·소비·핸들러 디스패치입니다. 엔진이 프레임 경계에서 이벤트를 처리할 때 씁니다. |
| **handle** | `handle`, `handle_manager` | 세대가 있는 핸들입니다. 해제된 핸들을 잘못 쓰면 조용히 통과하지 않고 거부할 수 있습니다. |
| **time** | `time`, `timer` | 현재 시각과 경과 시간 측정입니다. 입력 dt 계산과 계측에 씁니다. |
| **containers** | `intrusive_list` | 내부 연결 리스트 컨테이너입니다. |

---

## 2. 공통 규칙

- **복구할 수 있는 실패**(파일 없음, 잘못된 입력 등)는 오류 코드를 돌려주고, **일어나면 안 되는 상황**(불변식 위반)은 assert로 보고합니다.
- 코어와 상위 계층은 **예외 없이 빌드**할 수 있게 유지합니다.
- **hot path**에서 불필요한 동적 할당을 만들지 않습니다.

---

## 3. 코드 위치

| 폴더 | 대표 파일 |
|---|---|
| `src/nxt/core/jobs/` | `scheduler.hpp`, `worker_pool.hpp`, `worker.hpp`, `job.hpp`, `job_counter.hpp`, `thread_source.hpp`, `std_thread_source.hpp`, `parallel.hpp` |
| `src/nxt/core/diagnostics/` | `log.hpp`, `assert.hpp`, `profiler.hpp` |
| `src/nxt/core/memory/` | `allocator.hpp`, `arena.hpp`, `pool.hpp` |
| `src/nxt/core/concurrency/` | `spsc_queue.hpp`, `mpsc_queue.hpp` |
| `src/nxt/core/event/` | `event.hpp`, `event_queue.hpp`, `dispatcher.hpp` |
| `src/nxt/core/handle/` | `handle.hpp`, `handle_manager.hpp` |
| `src/nxt/core/time/` | `time.hpp`, `timer.hpp` |
| `src/nxt/core/containers/` | `intrusive_list.hpp` |
