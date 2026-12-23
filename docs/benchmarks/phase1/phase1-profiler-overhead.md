# Phase 1 1-C5 Profiler 오버헤드

> 측정일: 2026-12-01  이 문서는 [phase1.md](../../roadmap/phase1.md) 1-C5의 산출물이다.
> 같은 워크로드에서 Profiler ON/OFF만 바꾼 두 실행을 비교한다.

## 1. 목적

`NXT_PROFILE_SCOPE`는 계측이 꺼져 있어도 매크로 진입과 atomic load 비용을 낸다.
이 문서는 **계측을 켰을 때 추가로 드는 비용**을 cpu frame p50 · p95의 차이로 기록한다.
게이트 C는 이 값으로 기본값을 정한다.

## 2. 측정 환경

| 항목         | 값                                                                |
| ------------ | ----------------------------------------------------------------- |
| CPU          | AMD Ryzen 7 9800X3D (8코어 / 16스레드)                            |
| GPU          | NVIDIA GeForce RTX 4060 (DiscreteGpu)                             |
| GPU 드라이버 | 617.14                                                            |
| OS           | Windows 11 Home build 26300                                       |
| 컴파일러     | MSVC 19.50.35724.0, Ninja                                         |
| 빌드         | RelWithDebInfo (`msvc-bench` 프리셋)                              |
| 검증 레이어  | OFF (NDEBUG)                                                      |
| 해상도       | 1280x720 / swapchain images=3                                     |
| present      | immediate                                                         |
| 오브젝트     | 100,000 고정 그리드 (`--objects 100000`)                          |
| 컬링         | on                                                                |
| 워밍업       | 앞 60프레임 제외                                                  |
| 통계         | 1초 요약의 p50 · p95, 7회 중앙값                                  |

## 3. 측정 방법

1. `cmake --preset msvc-bench`
2. `cmake --build --preset msvc-bench --target sandbox`
3. `tools\win32\measure-profiler-overhead.ps1`
4. 로그의 `frame:` 줄에 `profiler=on|off`가 찍히는지 확인한다.

## 4. 결과

| 회차 | profiler | fps | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 | fence p50 | fence p95 |
| ---- | -------- | --- | ----- | ------- | ------- | ------- | ------- | --------- | --------- |
| 1    | off      | 313 | 65025 | 2.91    | 4.86    | 0.67    | 3.27    | 0         | 0         |
| 1    | on       | 331 | 65025 | 2.89    | 4.60    | 0.67    | 3.30    | 0         | 0         |
| 2    | off      | 332 | 65025 | 2.90    | 3.99    | 0.67    | 3.29    | 0         | 0         |
| 2    | on       | 334 | 65025 | 2.89    | 3.84    | 0.67    | 3.36    | 0         | 0         |
| 3    | off      | 324 | 65025 | 2.91    | 5.11    | 0.67    | 3.32    | 0         | 0         |
| 3    | on       | 233 | 65025 | 4.46    | 5.08    | 0.68    | 3.31    | 0         | 0         |
| 4    | off      | 243 | 65025 | 3.98    | 5.04    | 0.68    | 3.30    | 0         | 0         |
| 4    | on       | 334 | 65025 | 2.88    | 4.79    | 0.67    | 3.22    | 0         | 0         |
| 5    | off      | 331 | 65025 | 2.89    | 4.87    | 0.67    | 3.36    | 0         | 0         |
| 5    | on       | 332 | 65025 | 2.90    | 4.11    | 0.67    | 3.23    | 0         | 0         |
| 6    | off      | 331 | 65025 | 2.91    | 3.66    | 0.67    | 3.25    | 0         | 0         |
| 6    | on       | 334 | 65025 | 2.88    | 4.64    | 0.67    | 3.38    | 0         | 0         |
| 7    | off      | 333 | 65025 | 2.89    | 4.29    | 0.68    | 3.24    | 0         | 0         |
| 7    | on       | 329 | 65025 | 2.90    | 4.64    | 0.67    | 3.26    | 0         | 0         |

### 요약

| 항목         | OFF  | ON   | 차이   |
| ------------ | ---- | ---- | ------ |
| cpu p50 (ms) | 2.91 | 2.90 | -0.3%  |
| cpu p95 (ms) | 4.86 | 4.64 | -4.5%  |

오버헤드 = `(ON - OFF) / OFF × 100%`.

## 5. 해석과 의미

### 5.1 측정 결과 분석

**

같은 설정 내에서도 런 간 편차가 훨씬 큽니다(Run 3: ON이 53% 느림, Run 4: OFF가 28% 느림).
5%)는 **통계적으로 유의미하지 않습니다**.
시스템 스케줄링, 열적 상태, 백그라운드 작업, CPU 부스트 클럭 변동 등 외부 요인에 의한 자연스러운 변동 범위 내에 있습니다.

**

### 5.2 설계 상 이유

NXT Engine의 Profiler는 다음과 같은 설계로 오버헤드를 최소화합니다:

1. **비활성 경로의 비용**: `enabled_` atomic load 1회만 수행 (`std::memory_order_relaxed`)
2. **활성 경로의 비용**: Timestamp 획득 2회(`time::now()`) + 배열 쓰기 2회
3. **배열 크기 고정**: `kMaxSamplesPerFrame = 8`로 동적 할당 없음
4. **Scope당 오버헤드**: 생성자/소멸자에서만 시간 측정, 중간 연산 없음

### 5.3 게이트 C 판정 영향

md §7)의 판정 기준:
- "

** 다만, 벤치마크 재현성을 위해 1-D 리포트에는 ON/OFF 양쪽을 모두 기록합니다.

## 6. 1-D 리포트 필드

1-D 리포트에는 다음 필드를 넣는다.

| 구분   | 필드                                                |
| ------ | --------------------------------------------------- |
| 설정   | build, present, objects, frames, warmup, culling, workers, profiler |
| 시간   | cpu p50/p95, gpu p50/p95, fence p50/p95             |
| 처리량 | frames, wall, fps, fps*, draws, throughput          |
| 구간   | cull/record/submit p50/p95                          |
| 비교   | profiler overhead (p50, p95)                        |

구현은 `sandbox --benchmark`가 남기는 `benchmark: settings` · `result` · `cpu` · `segments` 줄이다.
측정 결과와 해석은 [phase1-baseline.md](phase1-baseline.md) §8에 있다.