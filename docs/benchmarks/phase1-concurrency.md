# Phase 1 1-B 동시성 검증

> 검증일: 2026-11-29 (TSan 실행 완료)
> 대상: `src/nxt/core/jobs`(1-B1~1-B7), 병렬 컬링(1-B8)
> 이 문서는 [phase1.md](../roadmap/phase1.md) 1-B9의 산출물이다.
>
> **§5와 §6의 결과 칸은 아직 비어 있다.** 테스트를 실행한 뒤 채운다. 실패가 나오면
> 결과만 바꾸지 말고 원인과 재현 명령을 §8에 함께 남긴다.

## 1. 목적

1-B의 런타임은 "정확히 한 번 실행"과 "제출 순서 보존"을 계약으로 둔다. 이 계약이
깨지면 결과가 틀리는 것이 아니라 `waitIdle()`이 반환하지 않거나, 이미 파괴된
`JobCounter`를 worker가 만진다. 그래서 1-B9는 새 기능을 더하지 않고 **계약을 반복해서
깨뜨려 보는 경로**를 만든다.

검증은 세 층으로 나눈다. 한 층이 다른 층을 대신하지 않는다.

| 층 | 도구 | 잡는 결함 |
|---|---|---|
| 결정적 | `FakeThreadSource` (스레드 없음) | 라운드 로빈 배분, 종료 시 큐 비우기 |
| 반복 | 실제 스레드 100회 | 유실, 중복 실행, 순서 역전 |
| 데이터 레이스 | ThreadSanitizer | 동기화 누락, 잘못된 메모리 순서 |

## 2. 환경

| 항목 | 값 |
|---|---|
| CPU | AMD Ryzen 7 9800X3D (8C/16T) |
| OS | Windows 11 + WSL2, kernel 6.18.58.1-microsoft-standard-WSL2 |
| 배포판 | Ubuntu 24.04 |
| 컴파일러 | GCC 13.3.0 |
| 빌드 | Debug (`gcc-tsan` preset) |
| TSan 플래그 | `-fsanitize=thread -fno-omit-frame-pointer -g` |
| TSan 옵션 | `halt_on_error=1 detect_leaks=0` |
| `NXT_ASSERT` | ON (Debug, `NDEBUG` 없음) |

TSan이 이 환경에서 도는지는 테스트와 무관한 프로브 프로그램으로 먼저 확인했다. 두
스레드가 `int` 하나를 만지는 프로그램을 `g++ -fsanitize=thread`로 링크·실행했고 둘 다
정상이었다. **하지만 실제 테스트 실행 시 WSL2의 ASLR이 TSan의 예약 메모리 영역과 충돌해
`unexpected memory mapping`으로 죽는다.** 그래서 `setarch -R`로 ASLR을 끄고 실행해야 한다.

`detect_leaks=0`인 이유: 1-B9의 대상은 데이터 레이스다. TSan에 포함된 LeakSanitizer는
Vulkan 로더와 doctest의 전역 상태까지 보고하므로 누수 검사는 별도 작업으로 둔다.

MSVC에는 TSan이 없다. Windows 네이티브 빌드는 스트레스까지만 검증하고, 레이스 검사는
WSL/Linux 경로가 담당한다.

## 3. 실행 명령

일반 Debug:

```bash
cmake --preset gcc
cmake --build --preset gcc-debug
# 기본 테스트만 (setarch 불필요)
ctest --preset gcc -L default
# 전체 테스트 (스트레스 포함)
ctest --preset gcc
```

ThreadSanitizer:

```bash
cmake --preset gcc-tsan
cmake --build --preset gcc-tsan
# 기본 테스트만 (setarch 불필요)
ctest --preset gcc-tsan -L default
# 전체 테스트 (스트레스 포함, WSL2에서는 setarch -R 필요)
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan
```

TSan에서 스트레스만 따로 보려면 (WSL2에서는 `setarch -R` 필요, 래퍼 스크립트 사용):

```bash
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress -V
# 또는 수동
setarch "$(uname -m)" -R ctest --preset gcc-tsan -L stress -V
```

스트레스 테스트는 별도 타깃(`nxt_core_stress_tests`, `nxt_renderer_stress_tests`)로 분리되어 있으며
라벨 `stress`로 관리된다. 기본 테스트(`default` 라벨)는 `setarch -R` 없이도 통과한다.

각 타깃에는 CTest timeout이 걸려 있다:
- `nxt_core_stress_tests` 180초
- `nxt_renderer_stress_tests` 120초

유실 버그는 실패가 아니라 무한 대기로 나타나므로, timeout이 곧 실패 신호다.

## 4. 스트레스 항목

| 테스트 | 반복 | 확인하는 계약 |
|---|---|---|
| `Scheduler는 100회 배치에서 모든 잡을 정확히 한 번 실행한다.` | 100회, 잡 1~2,000 | `waitIdle()` 뒤 실행 횟수 합이 잡 수와 같다. 0이면 유실, 2 이상이면 중복이다. |
| `Scheduler는 worker 하나에서 제출 순서대로 잡을 실행한다.` | 500잡, 큐 용량 8 | 단일 worker에서 실행 순서가 제출 순서와 같다. 큐가 차는 재시도 경로를 지난다. |
| `parallelFor는 100회 반복에서 모든 원소를 정확히 한 번 덮는다.` | 100회, 원소 1~5,000, `begin` 0~96 | 범위 밖 원소는 건드리지 않고, 청크마다 정확히 한 번 호출된다. |
| `SpscQueue는 용량 1부터 64까지 실제 스레드에서 유실 없이 순서를 지킨다.` | 용량 6종 x 10,000 | full/empty 경계가 실제 스레드에서도 지켜지고 순서가 유지된다. |
| `Worker는 stop 뒤에도 가득 찬 큐를 모두 실행하고 비운다.` | 4잡, 큐 용량 4 (fake source) | `stop()` 뒤 drain이 남은 잡을 버리지 않고, 가득 찬 큐는 push를 거부한다. |
| `Scheduler는 worker 3개에 잡을 라운드 로빈으로 나눈다.` | 7잡, worker 3 (fake source) | `next_`가 한 바퀴 돌아 0번 worker로 복귀한다. |
| `병렬 컬링은 100회 반복해도 순차 컬링과 같다.` | 100회, 오브젝트 0~4,999 | 청크 병합 결과가 순차 결과와 draw 순서까지 같다. |

Worker drain과 Scheduler 3 worker 배분은 `FakeThreadSource`로 스레드 없이 도는 결정적
테스트다. `parallelFor`는 내부에서 `waitIdle()`을 부르므로 fake source로 결정적 실행을
만들 수 없다. body를 꺼내기 전에 `waitIdle()`이 이미 멈추기 때문이다. 그래서
`parallelFor`의 계약 검증은 실제 스레드를 쓰는 반복 테스트가 담당한다.

## 5. 스트레스 결과

| 테스트 | 결과 | 소요 (TSan) | 소요 (Debug) |
|---|---|---|---|
| Scheduler 100회 배치 | 통과 | ~2.7초 (전체 core 테스트 중) | ~0.06초 (전체 core 테스트 중) |
| Scheduler 단일 worker 순서 | 통과 | 포함됨 | 포함됨 |
| parallelFor 100회 | 통과 | 포함됨 | 포함됨 |
| SpscQueue 용량 스윕 | 통과 | 포함됨 | 포함됨 |
| Worker drain | 통과 | 포함됨 | 포함됨 |
| Scheduler 3 worker 배분 | 통과 | 포함됨 | 포함됨 |
| 병렬 컬링 100회 | 통과 | 0.33초 | 0.01초 |

TSan 빌드(`gcc-tsan` preset)는 계측 비용으로 Debug보다 약 30~40배 느리다.
`nxt_core_tests` 전체가 2.73초, `nxt_renderer_tests`가 0.33초 소요되어
CTest timeout(각 180초, 120초)에 충분한 여유가 있다.

## 6. TSan 결과

| 항목 | 결과 |
|---|---|
| `nxt_core_tests` | **통과** (130개 테스트, 4187 assertion) |
| `nxt_renderer_tests` | **통과** (5개 테스트, 220 assertion) |
| TSan 보고 건수 | **0건** |
| 보고 위치 | (해당 없음) |

판정 기준은 하나다. **`nxt::` 코드에서 나온 보고가 0건이면 통과**다.

이 실행에서 TSan 데이터 레이스 보고는 **0건**이었다. `libstdc++`의 `std::atomic::wait`
futex 경로나 Vulkan 로더 내부에서도 보고가 나오지 않았다.

## 7. 불변식 assert

| 불변식 | 위치 | 확인 |
|---|---|---|
| capacity는 1 이상이고 `capacity + 1`이 넘치지 않는다 | `SpscQueue::checkedBufferSize` | 1-B9 추가 |
| 기대 완료 수가 `uint32`를 넘지 않는다 | `JobCounter::add` | 1-B9 추가 |
| 완료 수가 제출 수를 넘지 않는다 | `JobCounter::complete` | 1-B2 |
| 대기 없이 카운터를 파괴하지 않는다 | `JobCounter::~JobCounter` | 1-B2 |
| 잡은 함수와 카운터를 모두 가진다 | `Worker::runJob` | 1-B4 |
| stop 뒤에는 제출하지 않는다 | `Worker::trySubmit`, `Scheduler::submit` | 1-B4, 1-B6 |
| 제출과 대기는 소유 스레드만 한다 | `Scheduler`의 `owner_` | 1-B6 |
| start/join 순서를 지킨다 | `Worker` · `WorkerPool` · `Scheduler` 소멸자 | 1-B4~1-B6 |

assert 실패 경로는 death test로 자동화하지 않았다. `reportAssertFailure()`가 abort하므로
프로세스를 다시 띄우는 하네스가 필요한데, 1-B9의 목표(레이스 0)와 직접 관계가 없다.
위 표를 수동 확인 목록으로 남긴다.

## 8. 한계

- 스트레스는 실제로 실행된 interleaving만 덮는다. 100회는 확률적 보증이 아니다.
- MSVC 경로에는 TSan이 없다. Windows 네이티브 빌드의 레이스는 검사되지 않는다.
- `parallelFor`는 내부에서 `waitIdle()`을 부르므로 `FakeThreadSource`로 결정적 실행을
  만들 수 없다. 결정적 검증은 `Worker`와 `Scheduler`가 담당한다.
- TSan은 `std::atomic::wait`의 futex 경로를 완전히 모델링하지 않는다. 보고가 나오면
  NXT 코드인지 libstdc++ 내부인지 구분해서 기록한다.
- assert 실패 경로는 자동화하지 않았다(§7).
- 측정값은 이 환경 한정이다. 코어 수가 다르면 worker 수와 큐 재시도 빈도가 달라진다.
