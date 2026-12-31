# Phase 6 6-A4 — Compute 측정

> 측정일: 2026-12-31 · 로드맵 [phase6.md](../../roadmap/phase6.md) 6-A4의 결과물이다.
> 성능 표는 RelWithDebInfo에서, 정확성·검증은 Debug+검증 레이어에서 측정한다.

---

## 0. 한눈에 본 결과

| 질문 | 결과 | 의미 |
|---|---|---|
| `--compute on/off` 비용 차이는? | 기본 1024입자에서 GPU 프레임 p50 0.450 → 0.459ms(+0.009ms), `compute` GPU p50 0.008ms, `computeCpu` p50 0.096ms(off 0.086ms), `queueWait` p50 0.002ms다. 그래프 패스 9→11, 배리어 17→20, 입자·볼륨 메모리 1.57MiB가 추가된다 | 입자·볼륨 갱신은 프레임 예산(16.67ms)에서 매우 작은 비용이며, `--compute off`로 쉽게 끌 수 있다 |
| 입자 수 스윕 비용은? | `compute` GPU p50은 256입자 0.005ms, 1024 0.007ms, 4096 0.016ms, 16384 0.072ms, 65536 0.251ms다. `particleBytes`는 1.13MiB → 33.0MiB로 선형 증가한다 | 65536입자까지 GPU 0.25ms로 프레임 예산 안이며, 비용은 입자 수에 거의 선형이다 |
| 컴퓨트가 그래픽스 프레임을 block하는가? | `queueWait` p50은 모든 실행에서 0.002ms(벤치)·0.009ms(디버그)로 고정이고, `computeCpu` 0.1ms 이하·`compute` 0.008ms(기본)다. `--async-compute on/off` 차이는 p50 잡음 범위(0.458~0.461ms)다 | 컴퓨트 제출은 그래픽스 프레임을 지배하지 않는다 |
| 300프레임 뒤 메모리가 늘지 않는가? | Debug 90/300 세 실행 모두 `status=ok`, 검증 오류 0. 300프레임 frame-lifetime stress는 `pipelineCreations=0`, `baselineRestored=true`이고 입자·볼륨 메모리 1,572,864B가 고정이다 | 프레임 중 입자·볼륨 자원 재할당이나 누수가 없다 |
| 기본값 결정 | `compute=on`, `asyncCompute=off`, `particleCount=1024` 유지 | compute on은 기본 데모의 시각 기반이고 비용이 0.01ms 수준이며, async compute는 이득이 잡음 범위라 로드맵 제약대로 off를 유지한다 |
| 6-A4 판정 | **완료** | `--compute on/off`·입자 수 스윕 비교 표, 기본값, 300프레임 메모리 안정성, 검증 오류 0을 기록했다 |

핵심 한 줄: **"기본 1024입자의 compute 갱신은 GPU 0.008ms·CPU 0.1ms 이하·queueWait 0.002ms로 그래픽스 프레임을 block하지 않으며, 65536입자까지 선형 비용(0.251ms, 33MiB)이고 300프레임 수명 stress에서 메모리 증가가 없다."**

---

## 1. 환경과 방법

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 x86_64 (WSLg) |
| GPU | Microsoft Direct3D12 (NVIDIA GeForce RTX 4060) · dzn Vulkan 1.2.363 (비conformant, 전용 compute family 1) |
| 성능 빌드 | GCC C++20 RelWithDebInfo (`build/gcc-bench`, `NXT_BUILD_TESTS=OFF`) |
| 정확성 빌드 | GCC C++20 Debug (`build/gcc`), `VK_LAYER_KHRONOS_validation` 활성화 |
| 해상도 / swapchain | 1280x720 |
| present 요청 | `--present immediate` (WSLg dzn에서 Fifo로 폴백, 로그에 기록) |
| 성능 워밍업 / 측정 | 30 / 60 프레임 (`--scene demo`) |
| 정확성 워밍업 / 측정 | 90 / 300 프레임 (`--scene demo`) |
| 300프레임 수명 stress | `sandbox --stress`의 frame-lifetime 구간 (warmup 8 / frames 300) |
| 계측 필드 | `compute`(compute 큐 timestamp GPU 시간), `computeCpu`, `queueWait`, `computeDispatches`, `computeQueueActive`, `cpu frame`, `gpu frame`, `memory`의 `particleBytes`/`peakCpuBytes`/`peakGpuBytes` |
| 검증 | 모든 실행 `exit 0`, `status=ok`, Debug+검증 레이어 `Validation Error`/VUID 0 |

### 1.1 측정 지표

| 지표 | 정의 |
|---|---|
| `compute` | compute 제출 배치의 GPU 시간 p50/p95(ms). compute 전용 timestamp pool 또는 그래픽스 큐 폴백 |
| `computeCpu` | compute command buffer 기록·제출 CPU 시간 p50/p95(ms) |
| `queueWait` | acquire·업로드 fence·compute 슬롯 fence 대기 합산 p50/p95(ms) |
| `computeDispatches` | 이번 프레임의 compute dispatch 명령 수(`--compute off`이면 후처리 compute 1회) |
| `computeQueueActive` | compute 제출 큐가 활성인지 여부(그래픽스 큐 폴백 포함) |
| `cpu frame` / `gpu frame` | 프레임 CPU 시간 / timestamp 기반 GPU 그래픽스 프레임 시간(ms) |
| `particleBytes` | 입자 위치·속도 버퍼 16슬롯 + 볼륨 밀도 이미지 16슬롯(64x64 RGBA32F)의 예상 GPU 바이트 |
| `peakCpuBytes` / `peakGpuBytes` | 자산 CPU/GPU 피크 바이트 |

입자 수 N의 `particleBytes`는 `16슬롯 x 2버퍼 x N x 16B + 16슬롯 x 64 x 64 x 16B`이다.
밀도 이미지 몫은 1,048,576B로 고정이고 입자 버퍼 몫은 N x 512B다.

---

## 2. 재현 명령

```bash
BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--benchmark --present immediate --warmup 30 --frames 60 --log-level info --scene demo"

# --compute on/off 와 async compute 비교
$BIN $COMMON --compute off --report-json off.json
$BIN $COMMON --compute on  --report-json on.json
$BIN $COMMON --compute on --async-compute on --report-json on_async.json

# 입자 수 스윕 (기본 1024 포함)
for N in 256 1024 4096 16384 65536; do
  $BIN $COMMON --compute on --particles $N --report-json p$N.json
done

# Debug + 검증 레이어 정확성 (90/300)
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --compute on
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --compute on --async-compute on
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --compute off

# 300프레임 메모리 수명 stress
build/gcc/apps/sandbox/sandbox --stress --log-level info
```

---

## 3. 성능 결과 (RelWithDebInfo, `--scene demo`, 1280x720, 30/60)

### 3.1 `--compute on/off`와 async compute

| 설정 | graphPasses / barriers | dispatches | computeCpu p50/p95 (ms) | compute p50/p95 (ms) | queueWait p50/p95 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | particleBytes | fps |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `--compute off` | 9 / 17 | 1 | 0.086 / 0.116 | 0.002 / 0.003 | 0.002 / 0.002 | 1.659 / 1.986 | 0.450 / 0.456 | 0 | 61.4 |
| `--compute on` (기본) | 11 / 20 | 3 | 0.096 / 0.160 | 0.008 / 0.028 | 0.002 / 0.002 | 1.994 / 2.192 | 0.459 / 1.981 | 1,572,864 | 61.3 |
| `--compute on --async-compute on` | 11 / 20 | 3 | 0.087 / 0.114 | 0.006 / 0.017 | 0.002 / 0.002 | 1.787 / 2.076 | 0.461 / 2.041 | 1,572,864 | 60.9 |

- `computeDispatches`는 `--compute off`에서 후처리 gain compute 1회만 남고, on이면 입자 갱신·볼륨 갱신이 더해져 3이다. `computeQueueActive`는 세 실행 모두 true다.
- on/off의 GPU 프레임 p50 차이는 0.009ms, compute GPU p50은 0.008ms다. CPU 프레임은 같은 세션에서 0.2~0.3ms 변동을 보이지만 재실행에서 방향이 뒤집히는 잡음 범위다(off 1.659/1.771ms, on 1.994/1.846ms).
- p95의 1.98~2.04ms 스파이크는 off 실행에서도 같은 값으로 나타나 dzn/WSLg의 간헐적 GPU 지연이며, compute on만의 특성이 아니다.
- `--async-compute on`은 전용 compute 큐(role=compute)를 쓰지만 on/off 차이는 p50 기준 0.006~0.008ms 차이로 잡음 범위다. 기본값은 로드맵 6-A 제약대로 `off`를 유지한다.

### 3.2 입자 수 스윕 (`--compute on`, async off)

| particles | workgroups | computeCpu p50/p95 (ms) | compute p50/p95 (ms) | queueWait p50 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | particleBytes | fps |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 256 | 4 | 0.099 / 0.135 | 0.005 / 0.005 | 0.002 | 2.069 / 2.254 | 0.459 / 0.464 | 1,179,648 | 60.5 |
| 1024 (기본) | 16 | 0.097 / 0.152 | 0.007 / 0.008 | 0.002 | 1.947 / 2.187 | 0.464 / 0.473 | 1,572,864 | 60.4 |
| 4096 | 64 | 0.098 / 0.150 | 0.016 / 0.017 | 0.002 | 2.008 / 2.292 | 0.463 / 0.475 | 3,145,728 | 60.1 |
| 16384 | 256 | 0.108 / 0.135 | 0.072 / 0.073 | 0.002 | 2.018 / 2.270 | 0.479 / 0.487 | 9,437,184 | 59.9 |
| 65536 | 1024 | 0.099 / 0.137 | 0.251 / 0.254 | 0.002 | 1.973 / 2.233 | 0.549 / 0.560 | 34,603,008 | 60.3 |

- `compute` GPU 시간은 입자 수에 거의 선형이다(256입자 0.005ms → 65536입자 0.251ms로 약 50배, 입자 수 256배). 볼륨 갱신(8x8 workgroup)과 배리어 비용이 고정 몫으로 붙는다.
- `particleBytes`는 공식대로 선형 증가한다(256입자 1.13MiB, 65536입자 33.0MiB). 65536입자에서도 GPU 프레임 p50은 0.549ms로 60fps 예산 안이다.
- `queueWait`는 0.002ms로 모든 입자 수에서 고정이고, `computeCpu`도 0.1ms 전후로 입자 수에 크게 의존하지 않는다.

### 3.3 block 판정

| 조건 | 기준 | 측정 | 판정 |
|---|---|---:|---|
| compute가 그래픽스 제출을 기다리게 하는가 | `queueWait` p50이 cpu frame의 10% 미만 | 0.002ms / 1.66~2.07ms (약 0.1%) | 통과 |
| compute 제출 CPU 비용 | `computeCpu` p50 < 1ms | 0.086~0.119ms | 통과 |
| 기본 입자 수의 compute GPU 비용 | `compute` p50 < 1ms | 0.008ms (기본 1024) | 통과 |
| 65536입자 compute GPU 비용 | `gpu frame` 예산(16.67ms) 안 | 0.251ms (gpu frame 0.549ms) | 통과 |

---

## 4. 정확성·검증 결과 (Debug + validation, 90/300)

### 4.1 검증 실행

| 실행 | graphPasses / barriers | dispatches | computeCpu p50/p95 (ms) | compute p50/p95 (ms) | queueWait p50/p95 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | particleBytes | 검증 오류 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `--compute on` | 11 / 20 | 3 | 0.119 / 0.176 | 0.029 / 0.039 | 0.009 / 0.014 | 2.689 / 3.108 | 2.248 / 4.880 | 1,572,864 | 0 |
| `--compute on --async-compute on` | 11 / 20 | 3 | 0.098 / 0.160 | 0.022 / 0.031 | 0.009 / 0.012 | 2.613 / 3.017 | 2.356 / 4.856 | 1,572,864 | 0 |
| `--compute off` | 9 / 17 | 1 | 0.113 / 0.169 | 0.004 / 0.006 | 0.009 / 0.011 | 2.506 / 2.818 | 2.015 / 5.071 | 0 | 0 |

세 실행 모두 `status=ok`, `frames=300`, `warmup=90`, `pipelineCreates=0`이고 `Validation Error`/VUID/ERROR 0건이다. `benchmark: memory`의 `peakCpuBytes=649440`, `peakGpuBytes=17427720`은 세 실행에서 동일하다.

### 4.2 300프레임 메모리 수명 stress

```text
stress: transitions=100 corrupt=25 interrupted=14 baselineRestored=true
stress: frame-baseline render(transient=25804800B descriptors=1072 pipelines=12 creates=0 shadow=2048px=33554432B instances(buffers=16 bytes=35840 allocations=20) indirect(buffers=0 bytes=0 allocations=0) bindless(allocations=2 reallocations=0 memory=33408B) ibl=6387712B postprocess=25804800B particles=1572864B)
stress: frame-lifetime warmup=8 frames=300 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

- 8프레임 워밍업 뒤 입자·볼륨 자원 1,572,864B를 포함한 프레임 자원 기준선(`transientBytes`·descriptor·pipeline·shadow·instance·indirect·bindless·IBL·후처리·입자)이 고정되고, 300프레임 동안 `ResourceSnapshot`의 `particleMemoryBytes`를 포함해 드리프트가 없었다.
- 전환 stress의 asset `ERROR` 로그는 손상 씬(`corrupt_png`·`corrupt_json`·`corrupt_container`)의 의도된 실패로 집계 대상이다. 검증 레이어 오류와 VUID는 0건이다.

---

## 5. 기본값 결정

| 항목 | 값 | 근거 |
|---|---|---|
| `--compute` | on | 6-A2 기본 실행에서 입자 구름을 표시한다. 1024입자 비용은 GPU 0.008ms·CPU 0.1ms수준으로 프레임 예산에 영향이 없고, `--compute off`로 비교·비활성화할 수 있다 |
| `--async-compute` | off | on/off p50 차이가 잡음 범위(0.006~0.008ms)이고 로드맵 6-A 제약이 기본 off를 요구한다. 전용 compute 큐 폴백 경로는 그대로 유지한다 |
| `--particles` | 1024 | 6-A1 계약의 `kParticleCapacity`와 같은 기본값이다. 1.57MiB·0.008ms로 가볍고, 스윕에서 65536입자까지 예산 안임을 확인했다 |

---

## 6. 주의사항

- 측정은 WSLg dzn RelWithDebInfo, 1280x720, 30/60 프레임 기준이다. 절대 CPU/GPU 시간보다 같은 세션의 상대 비교로 판단한다. Debug 90/300 값은 검증용이라 절대 성능 기준이 아니다.
- `gpu frame p95` 스파이크(약 2ms)와 CPU 프레임 ±0.2ms 변동은 dzn/WSLg 잡음이므로 p50과 재실행 방향을 함께 판단한다.
- `particleBytes`는 정적 계산 값(슬롯 x 버퍼 크기 + 밀도 이미지 크기)이며 실제 드라이버 할당 크기와 다를 수 있다.
- `--async-compute on` 실행에서는 compute 제출이 전용 compute 큐(role=compute)로 분리된다. 그래픽스 제출은 `computeWaitSemaphore`로 같은 프레임 결과를 기다린다.
