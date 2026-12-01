# Phase 1 1-C5 Profiler 오버헤드

> 측정일: (측정 후 기입)
>
> 이 문서는 [phase1.md](../roadmap/phase1.md) 1-C5의 산출물이다. 같은 워크로드에서
> Profiler ON/OFF만 바꾼 두 실행을 비교한다.

## 1. 목적

`NXT_PROFILE_SCOPE`는 계측이 꺼져 있어도 매크로 진입과 atomic load 비용을 낸다. 이
문서는 **계측을 켰을 때 추가로 드는 비용**을 cpu frame p50 · p95의 차이로 기록한다.
게이트 C는 이 값으로 기본값을 정한다.

## 2. 측정 환경

| 항목     | 값                               |
| -------- | -------------------------------- |
| CPU      | (기입)                           |
| GPU      | (기입)                           |
| OS       | (기입)                           |
| 컴파일러 | (기입)                           |
| 빌드     | RelWithDebInfo (`msvc-bench`)    |
| 오브젝트 | 100,000 고정 그리드              |
| 컬링     | on                               |
| present  | immediate                        |
| 워밍업   | 앞 60프레임 제외                 |
| 통계     | 1초 요약의 p50 · p95, 7회 중앙값 |

## 3. 측정 방법

1. `cmake --preset msvc-bench`
2. `cmake --build --preset msvc-bench --target sandbox`
3. `tools\win32\measure-profiler-overhead.ps1`
4. 로그의 `frame:` 줄에 `profiler=on|off`가 찍히는지 확인한다.

## 4. 결과

| 회차 | profiler | fps | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 | fence p50 | fence p95 |
| ---- | -------- | --- | ----- | ------- | ------- | ------- | ------- | --------- | --------- |
|      |          |     |       |         |         |         |         |           |           |

### 요약

| 항목         | OFF | ON  | 차이 |
| ------------ | --- | --- | ---- |
| cpu p50 (ms) |     |     |      |
| cpu p95 (ms) |     |     |      |

오버헤드 = `(ON - OFF) / OFF × 100%`.

## 5. 1-D 리포트 필드

1-D 리포트에는 다음 필드를 넣는다.

| 구분   | 필드                                                |
| ------ | --------------------------------------------------- |
| 설정   | build, present, objects, culling, workers, profiler |
| 시간   | cpu p50/p95, gpu p50/p95, fence p50/p95             |
| 처리량 | n(frames), fps, draws, throughput                   |
| 구간   | cull/record/submit p50/p95                          |
| 비교   | profiler overhead (p50, p95)                        |
