# 프레임 성능 표본 시퀀스

프레임 성능을 어떻게 측정하고 요약하는지, Phase 4·5의 그래프·그림자·인스턴스·간접·IBL·후처리·compute 지표가 어디서 나오는지 설명합니다.

---

## 1. 성능 표본 수집 흐름

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop::frame
    participant Profiler
    participant Pending as 슬롯별 임시 표본
    participant Stats as FrameStats
    participant Engine

    FrameRunner->>FrameRunner: waitFence(frameIndex) — 이전 제출 완료 대기
    FrameRunner->>Pending: completePendingSample(frameIndex)
    Pending->>Stats: add(FrameSample)
    FrameRunner->>FrameRunner: acquireNextImage
    FrameRunner->>Profiler: beginFrame + resetQueryPool + frameBegin timestamp
    FrameRunner->>Profiler: Scope("record") 안에서 recordFrame 콜백 실행
    Note over FrameRunner: Engine이 camera·cull·batch Scope<br/>Renderer가 graph Scope 기록
    FrameRunner->>FrameRunner: recordCapture(선택), frameEnd timestamp, endCommandBuffer
    FrameRunner->>Profiler: Scope("submit")로 submit 측정, endFrame
    FrameRunner->>Pending: storePendingSample{cpuFrameNs, fenceWaitNs, drawCalls, segments}
    FrameRunner->>FrameRunner: present, frameIndex 다음 슬롯
    Note over Pending,Stats: 같은 슬롯을 다시 쓸 때 GPU timestamp와 shadow timestamp를 읽어 표본 완성
    Note over Stats: 초기 워밍업 60개 표본 버림, 이후 최근 240개 보관
    Note over Engine: run에서 약 1초마다, 루프 종료 후에도 호출
    Engine->>Engine: logFrameSummary()
    Engine->>Stats: summary()
    Stats-->>Engine: p50, p95 등 FrameSummary
    Engine->>Stats: clear()
    Engine->>Engine: FrameSummary + Renderer::lastGraphStats()로 로그 출력
```

CPU 표본은 `FrameLoop::frame()`이 끝날 때 슬롯별 임시 표본에 저장하고, GPU 시간은 그 슬롯을 다음에 재사용할 때 fence가 끝난 뒤 timestamp를 읽어 채웁니다.
그래서 마지막 레인 수만큼의 표본은 아직 통계에 들어가지 않은 상태로 남을 수 있습니다.
벤치마크 종료 전 `flushStats()`가 남은 fence를 기다려 이 표본들을 마저 넣습니다.

---

## 2. 측정 항목 설명

### 2.1 FrameSummary

| 항목 | 설명 |
|---|---|
| **CPU 시간** | `frame()` 측정 시작부터 submit 반환 후까지. Present 호출 시간은 제외합니다. |
| **GPU 시간** | command buffer에 기록한 시작·종료 timestamp의 차이. 미지원 시 fence 대기 시간을 근사값으로 쓰고 `gpu~`로 표시합니다. |
| **shadowGpu** | 그림자 패스 시작·종료 timestamp의 차이. 그림자가 꺼졌거나 타임스탬프가 없으면 리포트에서 `n/a`로 표시합니다. |
| **fence 시간** | CPU가 이 레인의 이전 제출 완료를 기다린 시간. |
| **p50** | 중앙값. 짝수 표본은 가운데 두 값의 평균입니다. |
| **p95** | nearest-rank `ceil(0.95 × n)`번째로 작은 값. 표본이 20개 이하면 최댓값과 같습니다. |
| **draws** | 가장 최근 표본의 ScenePass 씬 draw 수입니다. 그림자·sky·grid·copy draw는 포함하지 않습니다. |
| **segments** | Profiler 구간별 중앙값·p95입니다. `record`, `camera`, `cull`, `batch`, `graph`, `submit` 등이 기록됩니다. |

`record` 구간은 `recordFrame` 콜백 전체를 감쌉니다.
그래서 `camera`, `cull`, `batch`, `graph` 구간의 시간은 `record` 안에 포함됩니다.
`submit`은 record 콜백 밖에서 따로 측정되므로 `record`와 합산하면 중복이 아니라 완전히 분리된 구간입니다.

로그의 `n`은 clear 이후 완료 표본 수입니다.
240개를 넘으면 퍼센타일은 최근 240개로 계산합니다.
GPU 시간이 0인 표본은 GPU 통계에서 제외합니다.

`clear()`는 표본을 비우지만 워밍업 진행 상태는 유지합니다.
`restart(warmup)`는 표본을 비우고 워밍업 카운터까지 새 값으로 되돌립니다.

### 2.2 Renderer GraphStats

`Renderer::lastGraphStats()`는 마지막으로 기록한 프레임의 렌더 그래프·패스 통계입니다.
FrameStats처럼 여러 프레임의 p50/p95를 내는 값이 아니라 **마지막 프레임의 값**입니다.

| 필드 | 의미 |
|---|---|
| `passCount` | 이번 프레임 그래프의 패스 수. shadow/sky/grid/copy 토글에 따라 달라집니다. |
| `barrierCount` | 컴파일이 계획한 배리어 수와 마무리 배리어 수의 합. RenderPass에 맡긴 첨부 전이도 포함합니다. |
| `transientBytes` | `TransientPool`에 캐시된 transient 이미지의 추정 바이트 합. |
| `materialBinds` | ScenePass가 set 1(base color)을 bind한 횟수. |
| `descriptorUpdates` | ScenePass frame uniform set 누적 기록 수 + TextureUploader의 texture set 누적 기록 수. 프레임 중에는 늘지 않아야 합니다. |
| `pipelineCount` | ScenePass가 보유한 파이프라인 수. 기본 설정과 offscreen 형식 분리 시 8입니다. |
| `pipelineCreations` | 프레임 기록 중 새로 만든 ScenePass 파이프라인 수. 계약상 0입니다. |
| `shadowResolution` | 그림자 맵 한 변 픽셀 수. 그림자 off면 0입니다. |
| `shadowMemoryBytes` | 그림자 맵 예상 메모리(`resolution² × 8`). 그림자 off면 0입니다. |
| `batches` | 이번 프레임 배치 수. 인스턴싱 off면 0입니다. |
| `instancesPerDraw` | 배치당 인스턴스 수 중앙값. 배치가 없으면 0입니다. |
| `instanceUploadBytes` | 이번 프레임 인스턴스 버퍼에 복사한 바이트(`count × 80`). |
| `instanceBufferCount` | 살아 있는 인스턴스 슬롯 버퍼 수. |
| `instanceBufferBytes` | 인스턴스 슬롯 버퍼 총 바이트. |
| `instanceAllocationCount` | 인스턴스 슬롯 버퍼를 (재)할당한 누적 횟수. 워밍업 뒤에는 늘지 않아야 합니다. |
| `iblGpu` | IBL 생성 패스(irradiance·pre-filtered·BRDF LUT) GPU 시간. 첫 프레임에만 작업이 있고 이후 프레임은 0 구간입니다 (5-D5). |
| `postprocessGpu` | 후처리 패스(bloom 추출·blur·tonemap) GPU 시간 합계입니다 (5-D5). |
| `iblBytes` | persistent IBL 자원(irradiance·pre-filtered·BRDF LUT) GPU 바이트입니다 (5-D5). |
| `postprocessBytes` | 후처리 transient 버퍼(hdrScene·bloom 3장) 예상 GPU 바이트입니다 (5-D5). |

그래프 통계는 렌더러가 직접 소유한 상태에서 오고, 일부는 Engine `logFrameSummary()`가 합쳐 로그에 출력합니다.
프레임 요약 로그의 Phase 4 필드는 `batches`, `instancesPerDraw`, `graphPasses`, `barriers`, `transientBytes`, `materialBinds`, `descriptorUpdates`, `pipelines`, `pipelineCreates`, `instanceUploadBytes`, `instanceBuffers`, `instanceBufferBytes`, `instanceAllocations`입니다.
Phase 5-C 이후에는 `uploadCpu/uploadGpu`, `computeCpu/compute`, `queueWait`, `computeQueueActive/computeDispatches`, `indirectDraws`, `indirectBuffers/indirectBufferBytes/indirectAllocations`(5-C6부터 GPU cull/multi writer 슬롯 포함)도 함께 기록합니다. 5-C5 GPU 컬링 부채 해소부터 GPU cull 3단계 dispatch가 `computeDispatches`에 포함되고, GPU cull/multi 슬롯은 36버퍼·190,840,896B(182.0MiB)입니다. 5-C6·5-C5 GPU 컬링 부채 해소의 전체 표와 GPU 구동 경로 한계·해소 결과는 [phase5-c6.md](../../benchmarks/phase5/phase5-c6.md)에 있습니다.
5-D5부터 `iblGpu`, `postprocessGpu`와 `memory`의 `iblBytes`, `postprocessBytes`가 추가되며, IBL·후처리 on/off와 환경 맵 해상도 스윕 결과는 [phase5-d5.md](../../benchmarks/phase5/phase5-d5.md)에 있습니다.
그림자 해상도·메모리는 벤치마크 결과 로그와 JSON 리포트에 들어가고, 일반 프레임 요약 로그에는 포함하지 않습니다.

---

## 3. 종료 시 성능 요약

일반 `run()`의 `logFrameSummary()`는 이미 `FrameStats`에 들어온 표본만 출력합니다.
종료 직전 `pendingSamples_`에 남아 있는 표본을 추가로 완성하거나 수집하지는 않습니다.

리사이즈에서도 `destroyFrames()`가 슬롯별 임시 표본을 비우므로 아직 수집되지 않은 표본은 버려집니다.

---

## 4. 벤치마크 모드

벤치마크 모드는 다릅니다.
`resetStats(warmup)`가 표본과 워밍업 상태를 새로 시작하고, 정해진 워밍업·측정 프레임을 실행한 뒤 종료 직전 `flushStats()`가 남은 fence를 기다려 마지막 표본까지 넣습니다.

아래는 10만 인스턴스 + `--shadow off` 실행의 리포트 예시입니다.

```text
[INFO][Engine][FrameLoop] benchmark: result status=ok frames=60 warmup=30 wall=1.216s fps=49.3 fps*=125.5 throughput=6.21M/s draws=1 batches=1 instancesPerDraw=9.9e+04 profiler=on graphPasses=4 barriers=8 transientBytes=3686400 materialBinds=1 descriptorUpdates=17 pipelines=8 pipelineCreates=0 shadowResolution=0 shadowBytes=0 instanceUploadBytes=7912800 instanceBuffers=16 instanceBufferBytes=41958400 instanceAllocations=20
[INFO][Engine][FrameLoop] benchmark: cpu p50=7.965 p95=10.088ms gpu p50=8.632 p95=11.528ms shadowGpu n/a fence p50=0.159 p95=0.235ms
[INFO][Engine][FrameLoop] benchmark: segments record p50=7.082 p95=8.774ms cull p50=1.360 p95=1.900ms batch p50=4.148 p95=4.700ms graph p50=0.020 p95=0.026ms submit p50=0.037 p95=0.056ms
```

`wall`은 워밍업을 뺀 측정 구간이고, `fps`는 그 구간의 실제 제시 프레임률입니다.
`fps*`는 `1000 / cpu p50` 상한입니다.
`throughput`은 `fps × world object count`를 M/s로 나타낸 값입니다.

벤치마크 리포트의 `settings` 줄은 실행 조건(씬 종류, 오브젝트/인스턴스 수, 메시/재질 수, 프레임·워밍업, worker 수, 전환·카메라 동작, 기능 플래그, present mode, 빌드 형식)을 남깁니다.
`--report-json PATH`를 주면 같은 결과를 JSON으로 저장합니다.
JSON에는 `features`, `settings`, `camera`, `shadow`, `result`, `cpuMs`, `gpuMs`, `fenceMs`, `iblGpuMs`, `postprocessGpuMs`, `segments`, `assets`, `peak`가 들어가고, `shadow`에는 bias 상수·PCF 설정·해상도·메모리·`gpuP50Ms`/`gpuP95Ms`가 포함됩니다. `settings`에는 IBL 해상도·밉 수와 `postprocess`/`exposure` 설정이, `result`에는 `iblMemoryBytes`·`postprocessMemoryBytes`가 포함됩니다 (5-D5).

### 4.1 FIFO 폴백과 fps 해석

샌드박스의 기본 present mode는 `fifo`입니다.
`--present immediate`를 요청해도 surface나 드라이버가 지원하지 않으면 FIFO로 폴백하고 경고를 남깁니다.
WSLg dzn 환경에서는 실제로 이 폴백이 일어나므로, `fps`가 60 부근으로 보이는 것은 엔진의 프레임 제한이 아니라 VSync(FIFO) 때문입니다.

그래서 WSLg에서는 `fps`보다 다음 값을 중심으로 비교합니다.

- `cpu p50/p95`
- `gpu p50/p95`
- `shadowGpu p50/p95`
- `fence p50/p95`
- `record`, `cull`, `batch`, `graph`, `submit` 구간
- `draws`, `batches`, `materialBinds`, `instanceUploadBytes`, `barrierCount` 같은 작업량 지표

Phase 4 측정 결과는 [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md)와 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md)에 있습니다.

---

## 5. 핵심 코드

- [`src/nxt/core/diagnostics/profiler.cpp`](../../../src/nxt/core/diagnostics/profiler.cpp)
- [`src/nxt/engine/frame/frame_stats.cpp`](../../../src/nxt/engine/frame/frame_stats.cpp)
- [`src/nxt/engine/frame/frame_loop.cpp`](../../../src/nxt/engine/frame/frame_loop.cpp)
- [`src/nxt/engine/benchmark/engine_benchmark.cpp`](../../../src/nxt/engine/benchmark/engine_benchmark.cpp)
- [`apps/sandbox/benchmark_report.cpp`](../../../apps/sandbox/benchmark_report.cpp)
