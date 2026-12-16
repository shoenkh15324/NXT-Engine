# 프레임 성능 표본 시퀀스

프레임 성능을 어떻게 측정하고 요약하는지 설명합니다.

---

## 1. 성능 표본 수집 흐름

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop
    participant Profiler
    participant Pending as 슬롯별 임시 표본
    participant Stats as FrameStats
    participant Engine
    FrameRunner->>Profiler: beginFrame()
    FrameRunner->>Profiler: Scope로 record / cull / camera / submit 측정
    FrameRunner->>Profiler: endFrame()
    FrameRunner->>Pending: storePendingSample(FrameSample{CPU 시간, fence 대기, draw 수})<br/>구간 표본은 함수가 profiler에서 복사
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

---

## 2. 측정 항목 설명

| 항목 | 설명 |
|---|---|
| **CPU 시간** | `frame()` 측정 시작부터 submit 반환 후 측정 시점까지. Present 호출 시간은 제외. |
| **GPU 시간** | command buffer에 기록한 시작·종료 timestamp의 차이. 미지원 시 fence 대기 시간을 근사값으로 쓰고 `gpu~`로 표시. |
| **fence 시간** | CPU가 GPU 작업 완료를 기다린 시간. |
| **p50** | 중앙값. 표본을 정렬했을 때 가운데 값. |
| **p95** | 95번 째 퍼센타일. `ceil(0.95 * m)`번째 값. `m`은 해당 지표의 표본 수. |
| **draws** | 가장 최근 표본의 draw call 수. |

`record` 안에는 `cull`과 `camera` 구간이 포함됩니다.
합산하면 중복이므로 주의하세요.

로그의 `n`은 clear 이후 완료 표본 수입니다.
240개를 넘으면 퍼센타일은 최근 240개로 계산합니다.
GPU 시간이 0인 표본은 GPU 통계에서 제외합니다.

`clear()`는 표본을 비우지만 워밍업 진행 상태는 유지합니다.
`restart(warmup)`는 표본을 비우고 워밍업 카운터까지 새 값으로 되돌립니다.

---

## 3. 종료 시 성능 요약

종료 시 `run()`의 `logFrameSummary()`는 이미 `FrameStats`에 들어온 표본만 출력합니다.
종료 직전 `pendingSamples_`에 남아 있는 표본을 추가로 완성하거나 수집하지는 않습니다.

리사이즈에서도 `destroyFrames()`가 슬롯별 임시 표본을 비우므로 아직 수집되지 않은 표본은 버려집니다.

---

## 4. 벤치마크 모드

벤치마크 모드는 다릅니다.
`resetStats(warmup)`가 표본과 워밍업 상태를 새로 시작하고, 종료 직전 `flushStats()`가 남은 fence를 기다려 마지막 표본까지 넣은 뒤 `summary()`를 읽습니다.

```text
[benchmark: result] status=ok frames=600 warmup=0 wall=9.741s fps=61.6
[benchmark: cpu] p50=0.454 p95=0.658ms gpu p50=1.703 p95=1.974ms fence p50=0.084 p95=0.131ms
[benchmark: segments] record p50=0.214 p95=0.301ms cull p50=0.147 p95=0.210ms camera p50=0.006 p95=0.009ms submit p50=0.037 p95=0.070ms
```

`wall`은 워밍업을 뺀 측정 구간이고, `fps`는 그 구간의 실제 제시 프레임률입니다.
`fps*`는 `1000 / cpu p50` 상한입니다.

핵심 코드: [`src/nxt/core/diagnostics/profiler.cpp`](../../../src/nxt/core/diagnostics/profiler.cpp), [`src/nxt/engine/frame_stats.cpp`](../../../src/nxt/engine/frame_stats.cpp).
