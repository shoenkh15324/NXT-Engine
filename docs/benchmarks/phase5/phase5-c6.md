# Phase 5 5-C6 — 비동기·GPU 구동 측정

> 측정일: 2026-12-27 · 로드맵 [phase5.md](../../roadmap/phase5.md) 5-C6의 결과물이며, 5-C5 GPU 컬링 부채 해소(workgroup 병렬화) 후 재측정한 표다.
> 성능 표는 RelWithDebInfo에서, 정확성·검증은 Debug+검증 레이어에서 측정한다.

---

## 0. 한눈에 본 결과

| 질문 | 결과 | 의미 |
|---|---|---|
| GPU 구동 경로가 검증되는가? | multi/GPU cull/5-B verify 모두 `mismatchBytes=0`, Debug 300프레임 캡처 3쌍 모두 `maxDiff=0`, 검증 오류 0 | 5-B4·5-C4·5-C5 경로가 같은 visible 집합과 화면을 만든다 |
| 10k 이상에서 5-B4 대비 `cpu record`가 줄어드는가? | 10k: 5.17 → 3.54ms(gpu cull multi), 100k: 32.32 → 12.68ms(gpu cull multi), 100k cpu multi 9.18ms | 다중 간접 드로우가 CPU record 비용을 크게 줄인다 |
| `cpu submit`도 줄어드는가? | 100k: 0.113 → 0.095ms (gpu cull multi), 100k cpu multi 0.062ms. 10k submit은 0.05~0.11ms 잡음 범위 | 100k에서 5-B4 대비 제출 비용이 감소하지만 절대값은 작다 |
| 그래픽스 프레임이 compute/transfer로 block되는가? | `queue wait` p50 0.002~0.010ms로 CPU 프레임을 지배하지 않는다. 5-C5 GPU 컬링 부채 해소 workgroup 병렬화 후 100k GPU cull compute는 2.53ms(gpu cull multi), 10.08ms(gpu cull 단독)이다 | 5-C6의 29.79ms compute 병목을 해소했고 100k에서도 compute가 GPU 프레임 예산 안에 들어온다(§4.4) |
| 300프레임 뒤 메모리가 늘지 않는가? | stress frame-lifetime 300프레임 `baselineRestored=true`, `indirect(buffers=36 bytes=190840896 allocations=36)` 유지 | 슬롯 버퍼 9개(총 36개, 182.0MiB)가 8 워밍업 프레임 뒤 고정된다 |
| 업로드 큐·transfer 큐는? | 업로드 큐는 동작, dzn은 전용 transfer family가 없어 `--transfer-queue on`이 그래픽스 큐로 폴백한다 | transfer 큐는 기능 탐지 폴백 경로만 확인했다 |
| 기본값은? | 신규 스위치(`indirect`, `gpuCull`, `multiIndirect`, `asyncCompute`, `transferQueue`, `indirectVerify`)를 모두 opt-in(`false`)으로 유지 | 182.0MiB 슬롯 메모리·저부하 비용·dzn transfer 제약 때문에 기본 on 근거가 없다 |
| 게이트 C 판정 | **조건부 통과 유지 — 5-D 진행 가능** | 검증·CPU 제출 감소·queue wait 비지배·메모리 안정을 확인했고, 5-C5 GPU 컬링 부채를 해소해 GPU 컬링 compute 병목과 슬롯 메모리를 갱신했다(§7) |

핵심 한 줄: **"GPU 구동 경로는 정확성·메모리·CPU 제출에서 5-B4를 개선했고, 5-C5 GPU 컬링 부채 해소 workgroup 병렬 컬링으로 100k compute 병목도 해소했지만, 182.0MiB 슬롯 메모리와 저부하 비용 때문에 기본값은 opt-in으로 두고 5-D로 진행한다."**

---

## 1. 환경과 방법

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 x86_64 (WSLg) |
| GPU | Microsoft Direct3D12 (NVIDIA GeForce RTX 4060) · dzn Vulkan 1.2.363 (비conformant) |
| 성능 빌드 | GCC C++20 RelWithDebInfo (`build/gcc-bench`, `NXT_BUILD_TESTS=OFF`) |
| 정확성 빌드 | GCC C++20 Debug (`build/gcc`), `VK_LAYER_KHRONOS_validation` 활성화 |
| 해상도 / swapchain | 1280x720 |
| present 요청 | `--present immediate` (WSLg dzn에서 Fifo로 폴백, 로그에 기록) |
| 성능 워밍업 / 측정 | 30 / 60 프레임 |
| 정확성 워밍업 / 측정 | 90 / 300 프레임 |
| 성능 draw 스윕 | `--scene objects --objects N --bindless off --instancing off --multidraw off --shadow off`, N=1,000 / 10,000 / 100,000 |
| 캡처 | 389번 프레임 PPM 캡처 → `tools/compare_frames.py` 비교 |
| overall run | 모든 실행 `exit 0`, `status=ok`, 검증 오류(`Validation Error`) 0 |

### 1.1 경로 표기

| 표기 | CLI/의미 |
|---|---|
| `per_object` | `--indirect off` — 5-A3 이전 per-object draw 경로 |
| `indirect` | `--indirect on` — 5-B4 CPU 컬링 + GPU compact 간접 경로 |
| `gpu_cull` | `--indirect on --gpu-cull on` — 5-C4 GPU 컬링 per-source 간접 경로 |
| `cpu_multi` | `--indirect on --multi-indirect on` — CPU 컬링 + 5-C5 다중 간접 경로 |
| `gpu_cull_multi` | `--indirect on --gpu-cull on --multi-indirect on` — 5-C5 GPU 컬링 + 다중 간접 경로 |

`gpu_cull`/`multi` 계열은 `--async-compute on`으로 측정했다. `--indirect-verify on`은 별도로 표시하지 않는 한 off다.

### 1.2 측정 지표

| 지표 | 정의 |
|---|---|
| `draws` / `subDraws` | RHI draw 엔트리 수 / 실제 개별 draw 인수 수 |
| `indirectDraws` | 간접 draw 명령 수 |
| `batches` / `instancesPerDraw` | 다중 간접 구간 수 / 구간당 소스 수(평균) |
| `cpu record` / `cpu submit` | profiler `record` / `submit` 구간 p50/p95(ms) |
| `cpu` / `gpu` | 프레임 CPU 시간 / timestamp 기반 GPU 그래픽스 시간 p50(ms) |
| `compute` | compute 큐 timestamp GPU 시간 p50(ms) |
| `queue wait` | acquire·업로드 fence·compute 슬롯 fence 대기 합산 p50(ms) |
| `upload CPU` / `upload GPU` | 업로드 배치 CPU 기록·제출 시간 / overlay 업로드 GPU 시간 p50(ms) |
| `indirectBuffers` / `indirectBufferBytes` | 살아 있는 CPU 업로더 + GPU cull/multi 슬롯 버퍼 수·바이트(5-C6에서 writer 슬롯 포함) |

---

## 2. 재현 명령

```bash
BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--benchmark --present immediate --warmup 30 --frames 60 --log-level info"

# draw 수 스윕 (N=1000 / 10000 / 100000)
SCENE="--scene objects --objects $N --bindless off --instancing off --multidraw off --shadow off"
$BIN $COMMON $SCENE --indirect off --report-json perf_n${N}_per_object.json
$BIN $COMMON $SCENE --indirect on --report-json perf_n${N}_indirect.json
$BIN $COMMON $SCENE --indirect on --gpu-cull on --async-compute on --report-json perf_n${N}_gpu_cull.json
$BIN $COMMON $SCENE --indirect on --multi-indirect on --async-compute on --report-json perf_n${N}_cpu_multi.json
$BIN $COMMON $SCENE --indirect on --gpu-cull on --multi-indirect on --async-compute on \
  --report-json perf_n${N}_gpu_cull_multi.json

# 큐 구성 (N=10000, gpu cull + multi)
for q in "off off" "on off" "off on" "on on"; do
  set -- $q
  $BIN $COMMON $SCENE --indirect on --gpu-cull on --multi-indirect on \
    --async-compute $1 --transfer-queue $2 --report-json queue_$1_$2.json
done
$BIN $COMMON $SCENE --indirect on --gpu-cull on --multi-indirect on \
  --async-compute on --indirect-verify on --report-json queue_verify.json

# 업로드 바이트 스윕 (전환 주입으로 업로드 발생)
for mib in 1 4 16 64; do
  $BIN --benchmark --present immediate --warmup 10 --frames 60 --log-level info \
    --scene demo --bindless off --instancing off --multidraw off --shadow off \
    --transition-at 5 --upload-bytes $((mib * 1024 * 1024)) \
    --report-json upload_${mib}mib.json
done

# 정확성·검증 (Debug + validation, 90/300)
DBG=build/gcc/apps/sandbox/sandbox
${DBG} --benchmark --present immediate --warmup 90 --frames 300 --log-level info \
  --scene instances --instances 384 --bindless off --instancing off --multidraw off --shadow off \
  --indirect on --gpu-cull on --multi-indirect on --async-compute on --indirect-verify on \
  --capture-frame 389 --capture instances_multi.ppm --report-json verify_instances_multi.json

# 300프레임 메모리 수명 stress
${DBG} --stress --transitions 5 --log-level info \
  --gpu-cull on --multi-indirect on --async-compute on
```

---

## 3. 성능 결과 (RelWithDebInfo)

### 3.1 draw 수 스윕

| N / 경로 | draws | subDraws | batches | indirectDraws | instances | cpu record p50/p95 | cpu submit p50/p95 | cpu p50 | gpu p50 | compute p50 | queue wait | fps | indirect bytes |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1k per-object | 676 | 676 | 0 | 0 | 676 | 2.458/2.584 | 0.052/0.221 | 3.652 | 0.117 | 0.003 | 0.002 | 60.7 | 0 |
| 1k indirect | 676 | 676 | 0 | 676 | 676 | 2.613/2.883 | 0.056/0.138 | 3.900 | 0.117 | 0.287 | 0.002 | 60.6 | 32 MiB |
| 1k gpu cull | 1000 | 1000 | 0 | 1000 | 1000 | 1.773/1.938 | 0.063/0.200 | 2.962 | 0.123 | 0.082 | 0.002 | 60.7 | 182.0 MiB |
| 1k cpu multi | 1 | 676 | 1 | 1 | 676 | 2.823/3.147 | 0.094/0.221 | 4.343 | 0.126 | 0.037 | 0.002 | 60.8 | 182.0 MiB |
| 1k gpu cull multi | 1 | 1000 | 1 | 1 | 1000 | 1.957/2.196 | 0.058/0.198 | 3.439 | 0.124 | 0.036 | 0.002 | 60.4 | 182.0 MiB |
| 10k per-object | 6400 | 6400 | 0 | 0 | 6400 | 4.525/4.810 | 0.048/0.171 | 5.751 | 0.180 | 0.003 | 0.002 | 60.8 | 0 |
| 10k indirect | 6400 | 6400 | 0 | 6400 | 6400 | 5.173/5.564 | 0.052/0.133 | 6.287 | 0.225 | 2.665 | 0.002 | 60.7 | 32 MiB |
| 10k gpu cull | 10000 | 10000 | 0 | 10000 | 10000 | 6.213/6.663 | 0.074/0.176 | 7.387 | 0.294 | 1.282 | 0.002 | 60.7 | 182.0 MiB |
| 10k cpu multi | 1 | 6400 | 1 | 1 | 6400 | 3.397/3.788 | 0.061/0.230 | 4.937 | 0.243 | 0.222 | 0.002 | 60.9 | 182.0 MiB |
| 10k gpu cull multi | 1 | 10000 | 1 | 1 | 10000 | 3.538/4.441 | 0.105/0.139 | 5.113 | 0.249 | 0.266 | 0.002 | 60.5 | 182.0 MiB |
| 100k per-object | 65025 | 65025 | 0 | 0 | 65025 | 23.854/24.477 | 0.047/0.149 | 25.017 | 0.891 | 0.004 | 0.002 | 36.4 | 0 |
| 100k indirect | 65025 | 65025 | 0 | 65025 | 65025 | 32.319/33.465 | 0.113/0.194 | 33.555 | 1.315 | 25.565 | 0.002 | 16.0 | 32 MiB |
| 100k gpu cull | 100000 | 100000 | 0 | 100000 | 100000 | 50.956/53.139 | 0.197/0.308 | 52.375 | 2.002 | 10.078 | 0.002 | 14.8 | 182.0 MiB |
| 100k cpu multi | 2 | 65025 | 2 | 2 | 65025 | 9.178/9.392 | 0.062/0.150 | 11.033 | 1.440 | 1.996 | 0.002 | 60.6 | 182.0 MiB |
| 100k gpu cull multi | 4 | 100000 | 4 | 4 | 100000 | 12.684/13.554 | 0.095/0.149 | 14.891 | 1.505 | 2.531 | 0.003 | 49.3 | 182.0 MiB |

- 5-B4 대비(`indirect` 행, 5-C5 GPU 컬링 부채 해소 최적화 후 재측정):
  - 10k: `cpu record` 5.17 → 3.54ms(-31.6%) (gpu cull multi). cpu multi는 record 3.40ms(-34.3%), compute 0.222ms. submit은 0.05~0.11ms 범위로 절대값이 작고 측정 잡음 범위다.
  - 100k: `cpu record` 32.32 → 12.68ms(-60.8%), `cpu submit` 0.113 → 0.095ms(-15.9%) (gpu cull multi). cpu multi는 record 9.18ms(-71.6%), submit 0.062ms(-45.1%).
  - 같은 조건의 per-object는 100k record 23.85ms, submit 0.047ms였으므로 CPU record는 multi가 더 작지만 submit 절대값은 per-object가 가장 작다.
- 다중 간접 경로는 100k에서 `draws`를 65,025(간접) → 1~4(구간)로 줄였다. `gpu_cull_multi`는 GPU 컬링 입력 전체 100k를 32,768 소스 구간으로 나누고, 각 구간을 64-lane workgroup의 3단계 dispatch로 처리한다(5-C5 GPU 컬링 부채 해소).
- GPU culling 단독(`gpu_cull`)은 100k에서 `compute p50=10.08ms`(5-C6 84.67ms), record 50.96ms로 5-B4/다중 간접보다 느리다. GPU culling 단독으로는 CPU record 이득이 없어 다중 간접과 함께 써야 한다.
- `gpu_cull`/`multi` 경로는 프레임 슬롯 버퍼를 4개 swapchain 레인에 할당해 `indirectBufferBytes=190,840,896B(182.0MiB)`, 36버퍼를 쓴다. 5-C5 GPU 컬링 부채 해소에서 사용하지 않던 compacted plain/indexed 인수 버퍼를 제거하고 3단계 스캔용 버퍼를 추가해 5-C6의 190.0MiB(32버퍼)에서 182.0MiB(36버퍼)로 줄였다. CPU 인디렉트 경로의 32MiB보다 메모리 비용이 크다.

### 3.2 큐 구성 (`N=10000`, gpu cull multi)

| 구성 | cpu record p50 | cpu submit p50 | computeCpu p50 | compute p50 | queue wait | cpu p50 | gpu p50 | dispatch | 검증 오류 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| async off / transfer off | 3.838 | 0.051 | 0.098 | 0.266 | 0.002 | 5.345 | 0.249 | 4 | 0 |
| async on / transfer off | 3.995 | 0.061 | 0.088 | 0.266 | 0.002 | 5.612 | 0.250 | 4 | 0 |
| async off / transfer on | 3.476 | 0.054 | 0.094 | 0.266 | 0.002 | 4.822 | 0.247 | 4 | 0 |
| async on / transfer on | 3.868 | 0.059 | 0.087 | 0.267 | 0.002 | 5.475 | 0.250 | 4 | 0 |
| async on + verify on | 7.956 | 0.058 | 0.087 | 0.002(post-process만) | 0.002 | 9.494 | 0.251 | 1 | 0 |

- dzn은 전용 compute family(1)가 있어 `--async-compute on`이 compute 큐(role=compute)를 사용하고, 기본 `off`는 그래픽스 큐를 쓴다. on/off 차이는 측정 잡음 범위이며, compute 자체(약 0.27ms)는 동일하다.
- `dispatch=4`는 GPU cull 3단계(블록 집계 → 구간 prefix scan → 출력 압축)와 후처리 compute 1회를 합친 값이다. `computeDispatches`가 실제 dispatch 수를 반영하도록 5-C5 GPU 컬링 부채 해소에서 writer 반환값을 3으로 바꿨다.
- dzn에는 전용 transfer family가 없어 `--transfer-queue on`은 `transfer queue requested but no dedicated transfer queue; falling back to graphics queue` 경고 후 그래픽스 큐로 폴백한다.
- `--indirect-verify on`은 매 프레임 동기 compute submit·fence 대기·CPU 바이트 비교를 하므로 측정 경로에서 `cpu record`가 3.84→7.96ms로 증가한다. 기본 측정 경로(verify off)는 CPU fence/readback이 없다.
- 모든 구성에서 `queue wait` p50은 0.002ms(프레임 CPU 5~9ms의 0.1% 미만)로 CPU 큐 대기가 프레임을 지배하지 않았다.

### 3.3 업로드 바이트 스윕 (`--scene demo`, 전환 주입)

| upload budget | 업로드 완료 | uploads | deferred | dropped | upload CPU p50/p95 | upload GPU p50/p95 | queue wait | cpu p50 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 MiB | 1.24 MiB | 16 | 8 | 8 | 7.364/8.816 | 0.030/0.030 | 0.002 | 2.344 |
| 4 MiB | 33.24 MiB | 24 | 63 | 0 | 5.731/9.116 | 0.348/0.356 | 0.002 | 2.634 |
| 16 MiB | 33.24 MiB | 24 | 18 | 0 | 7.508/11.062 | 0.036/1.005 | 0.002 | 2.324 |
| 64 MiB | 33.24 MiB | 24 | 16 | 0 | 8.983/11.267 | 0.031/1.211 | 0.002 | 2.436 |
| 4 MiB + transfer on | 33.24 MiB | 24 | 63 | 0 | 3.904/8.547 | 0.348/0.351 | 0.002 | 2.620 |
| 16 MiB + transfer on | 33.24 MiB | 24 | 16 | 0 | 9.657/12.295 | 0.030/1.062 | 0.002 | 2.755 |

- 1MiB 예산은 5.59MiB 텍스처를 담지 못해 텍스처 8건이 dropped(16 mesh uploads만 완료, 1.24MiB)됐다. 4MiB 이상은 24건(33.24MiB)이 모두 완료됐다.
- 업로드 CPU p50은 약 5.7~9.0ms, 업로드 GPU p50은 0.03~0.35ms(최대 p95 1.21ms)로 업로드가 그래픽스 CPU 프레임을 지배하지 않았고 `queue wait`도 0.002ms였다.
- `--transfer-queue on`은 dzn에서 그래픽스 큐 폴백이라 off와 같은 경로이며, 전용 transfer 큐에서의 이득은 이 환경에서 측정할 수 없다.
- 5-C5 GPU 컬링 부채 해소 변경은 GPU cull writer만 대상으로 하므로 업로드 스윕 값은 5-C6 측정을 유지한다.

---

## 4. 정확성·검증 결과 (Debug + validation, 90/300)

### 4.1 캡처 비교

| 검증 | draws | subDraws | batches | cpu record | cpu submit | cpu p50 | gpu p50 | queue wait | indirect bytes | 검증 오류 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| instances 384 multi | 1 | 384 | 1 | 3.751 | 0.074 | 5.819 | 0.523 | 0.010 | 182.0 MiB | 0 |
| instances 384 gpu cull | 384 | 384 | 0 | 3.304 | 0.072 | 4.574 | 0.146 | 0.010 | 182.0 MiB | 0 |
| instances 384 per-object | 384 | 384 | 0 | 3.544 | 0.076 | 5.722 | 0.835 | 0.010 | 0 | 0 |
| demo materials 8 multi | 4 | 48 | 4 | 6.747 | 0.072 | 10.177 | 0.308 | 0.009 | 182.0 MiB | 0 |
| demo materials 8 multi off | 48 | 48 | 0 | 4.158 | 0.075 | 6.347 | 0.632 | 0.009 | 32.0 MiB | 0 |

- `instances 384`: multi vs gpu cull, multi vs per-object 모두 `maxDiff=0 diffPixels=0/921600`.
- `demo materials 8`(bindless off): multi vs multi off `maxDiff=0 diffPixels=0/921600`.
- 모든 `--indirect-verify on` 실행에서 `mismatchBytes=0`(`indirect multi active`/`indirect gpu cull active`/`indirect gpu writer active`), 검증 레이어 오류 0.
- 추가로 Debug에서 100k objects `gpu-cull` 단독/`gpu-cull + multi-indirect`를 1/2 프레임 `--indirect-verify on`으로 실행해 각각 `visible=65025 mismatchBytes=0`, `segments=4 visible=65025 mismatchBytes=0`을 확인했다.

### 4.2 300프레임 메모리 수명

```text
stress: frame-baseline ... pipelines=12 creates=0 ... instances(buffers=16 bytes=20480 allocations=16)
        indirect(buffers=36 bytes=190840896 allocations=36)
stress: frame-lifetime warmup=8 frames=300 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

- 8프레임 워밍업 뒤 36개 간접·GPU 컬링 버퍼(190,840,896B, 182.0MiB)와 36회 할당이 기준선으로 잡히고, 300프레임 동안 `indirectBufferCount/Bytes/allocationCount`·인스턴스·transient·descriptor·pipeline 상태가 드리프트하지 않았다.
- 검증 오류 0, VUID 0. stress 로그의 `[ERROR]` 3건은 손상 fixture(`corrupt_png`, `corrupt_json`, `corrupt_container`)의 의도된 로드 실패다.

### 4.3 5-C6에서 추가·수정한 코드

- GPU culling·multi 슬롯 버퍼 통계(`IndirectGpuWriter::bufferCount/Bytes/AllocationCount`)를 `RendererGraphStats.indirect*`와 `ResourceSnapshot`·stress frame-lifetime 비교에 연결해 실제 메모리 추이를 측정 가능하게 했다.
- 다중 간접 구간을 `kIndirectMultiSegmentChunk=32768` 소스 단위로 나눠 compute dispatch 범위를 나눴다. 5-C6 당시 100k에서 compute 84.7ms(단일 dispatch) → 29.8ms(4 dispatch), `draws` 1→4로 CPU record/submit 이득을 유지했다.
- `Mat4`에 `alignas(16)`을 추가해 RelWithDebInfo에서 SSE 정렬 UB로 인한 세그먼트 폴트를 제거했다.

### 4.4 5-C5 GPU 컬링 부채 해소에서 추가·수정한 코드

- `indirect_cull.comp`을 `local_size_x=64`로 바꾸고 3단계 dispatch로 분리했다.
  1. 블록 집계: 64소스 블록마다 visible/plain/indexed 개수와 소스별 가시성(`sourceVisible`)을 계산한다.
  2. 구간 prefix scan: 구간마다 블록별 visible 누적 오프셋(`blockOffsets`)과 전체 count를 계산한다.
  3. 출력 압축: 각 소스가 구간 안 순서 보존 visible ordinal로 `sourcePlainOut`/`sourceIndexedOut`/`recordsOut`을 coalesced하게 작성한다.
- workgroup 내부 스캔은 shared memory Hillis-Steele exclusive scan을 사용하고, `recordCull`은 dispatch 사이에 compute storage buffer barrier를 기록한다.
- `SegmentGpuDesc`에 `blockStart`를 두고, 슬롯에 `blockSums`, `blockOffsets`, `sourceVisible` scratch 버퍼를 추가했다. 사용하지 않던 compacted `plainArgs`/`indexedArgs` 버퍼를 제거해 슬롯 메모리는 190.0MiB(32버퍼)에서 182.0MiB(36버퍼)로 줄었다.
- `recordCompute`가 실제 기록한 compute dispatch 수를 반환하도록 바꿔 `computeDispatches`가 cull 3단계를 반영하게 했다.
- `kIndirectCullWorkgroupSize=64` 상수를 추가하고 `indirect_buffer_test`에서 청크 배수·workgroup 크기를 검증한다.
- 100k GPU cull multi compute는 29.792 → 2.531ms(-91.5%), GPU cull 단독은 84.669 → 10.078ms(-88.1%), cpu multi는 29.927 → 1.996ms(-93.3%)로 감소했고 `fps`는 19.1 → 49.3으로 올랐다.

---

## 5. 기본값과 게이트 C 판정

### 5.1 기본값

| 기능 | 기본값 | 근거 |
|---|---|---|
| `indirect` | off | 5-B4 결정 유지. CPU 경로에서 `cpu record`가 증가하고, 고 draw 수에서만 multi와 함께 이득 |
| `gpuCull` | off | 5-C5 GPU 컬링 부채 해소 후 100k compute는 2.53ms(gpu cull multi)·10.08ms(단독)로 프레임 예산 안이다. 다만 GPU cull/multi 슬롯 182.0MiB(36버퍼) 메모리와 단독 경로의 CPU record 비용 때문에 opt-in 유지 |
| `multiIndirect` | off | 10k/100k에서 CPU record·submit 이득과 100k compute 2.0~2.5ms를 확인했지만, 182.0MiB 슬롯 메모리와 1k 저부하 비용 때문에 opt-in 비교용으로 유지 |
| `asyncCompute` | off | dzn 전용 compute 큐에서 on/off 차이가 잡음 범위이고, 기본 렌더러의 후처리 compute 비용이 작다 |
| `transferQueue` | off | dzn에 전용 transfer family가 없어 폴백되며, 업로드 큐만으로 `queue wait`가 작다 |
| `indirectVerify` | off | verify on은 동기 fence·readback으로 `cpu record`를 3.84→7.96ms 증가시키므로 검증 전용 |

### 5.2 게이트 C

- **조건부 통과 유지 — 5-D로 진행한다.**
  - 비동기 compute 큐·GPU 컬링·다중 간접 드로우가 Debug+검증 레이어에서 300프레임 검증 오류 0, 캡처 `maxDiff=0`, `mismatchBytes=0`으로 확인됐다.
  - 10k/100k에서 5-B4 `indirect` 대비 `cpu record`·`cpu submit`이 감소했고(`gpu cull multi`: 100k record -60.8%, submit -15.9%), `queue wait` p50은 0.002~0.003ms로 프레임을 지배하지 않았다.
  - 300프레임 뒤 메모리 증가가 없고, 업로드 예산 4MiB 이상에서 업로드와 그래픽스 프레임이 분리됐다.
  - **5-C5 GPU 컬링 부채 해소:** 100k GPU culling compute 병목(29.79 → 2.53ms)과 슬롯 메모리(190.0 → 182.0MiB)를 workgroup 3단계 스캔/압축으로 해소하고 표·기본값 판단을 갱신했다(§4.4, §7). 기본값은 여전히 opt-in이다.

---

## 6. 한계

- 성능은 WSLg dzn RelWithDebInfo, 1280x720, 30/60 프레임 기준이다. 절대 CPU/GPU 시간보다 동일 세션의 상대 비교로 판단한다. 정확성 검증은 Debug 90/300과 검증 레이어를 사용했다.
- dzn은 전용 transfer queue가 없어 `--transfer-queue on`의 실제 병렬 업로드 이득은 측정하지 못했다.
- 5-C5 GPU 컬링 부채 해소 후 100k GPU cull multi compute는 2.53ms로 프레임 예산 안이며, 단독 gpu cull은 10.08ms다. 다만 GPU cull/multi 슬롯은 여전히 182.0MiB로 CPU indirect 32MiB보다 크고, 저부하에서는 multi 이득이 없어 기본값은 opt-in으로 유지한다.
- `--indirect-verify on`은 검증 전용 동기 경로이므로 성능 표는 verify off 기준이다.

---

## 7. 5-C5 GPU 컬링 부채 해소

이 이슈는 Phase 6의 과학 시각화 compute framework 작업이 아니라 **Phase 5의 5-C5에서 만든 GPU 컬링·다중 간접 경로의 성능 부채**이므로 `5-C5` GPU 컬링 부채로 관리했고, 5-C6 측정에서 확인한 뒤 해소했다. Phase 6의 6-A는 파티클·볼륨용 compute framework이므로 소유권이 아니며, Phase 5 §8의 meshlet/object culling 후보와도 구분한다.

- **당시 현상:** `indirect_cull.comp`은 `local_size_x=1` 단일 invocation이 소스를 순차 처리했다. `--scene objects` 100k는 같은 키라 32,768 소스 청크 4개로만 dispatch되어 invocation 하나가 32k 소스를 순차 처리했고, 그 결과 compute p50 29.8ms, GPU cull/multi 슬롯 190.0MiB가 됐다.
- **해소 구현:**
  - `local_size_x=64` workgroup 단위 병렬 컬링과 shared memory Hillis-Steele exclusive scan 기반 순서 보존 compaction을 3단계 dispatch로 구현했다(§4.4).
  - 블록 집계·구간 prefix scan·출력 압축을 분리하고, compute storage buffer barrier로 stage 간 의존성을 명시했다.
  - 사용하지 않던 compacted plain/indexed 인수 버퍼를 제거하고 scratch 3종(`blockSums`, `blockOffsets`, `sourceVisible`)을 추가해 슬롯 메모리를 182.0MiB로 줄였다.
  - `--multi-indirect off` 및 미지원 환경의 5-B/5-C4 폴백 경로는 그대로 유지하고, 5-C4 단독 GPU cull 검증도 통과한다.
- **재측정 결과:** 100k GPU cull multi compute 29.792 → 2.531ms, gpu cull 단독 84.669 → 10.078ms, cpu multi 29.927 → 1.996ms. 100k `gpu_cull_multi` fps 19.1 → 49.3, `indirectBufferBytes` 199,229,504 → 190,840,896B(36버퍼). Debug 90/300 캡처 3쌍 `maxDiff=0`, 300프레임 stress `baselineRestored=true`, 검증 오류 0, `mismatchBytes=0`.
- **수용 기준 충족:** 100k GPU culling compute가 60fps 프레임 예산 안으로 내려갔고, 재측정 표·기본값 판단·검증 결과를 이 문서에 갱신했다.
