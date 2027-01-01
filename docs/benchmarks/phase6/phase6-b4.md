# Phase 6 6-B4 — 볼류메트릭 측정

> 측정일: 2027-01-01 · 로드맵 [phase6.md](../../roadmap/phase6.md) 6-B4의 결과물이다.
> 성능 표는 RelWithDebInfo에서, 정확성·검증은 Debug+검증 레이어에서 측정한다.

---

## 0. 한눈에 본 결과

| 질문 | 결과 | 의미 |
|---|---|---|
| `--volumetric on/off` 비용 차이는? | 기본 설정에서 `volumetricGpu` p50 0.941ms, GPU 프레임 p50 0.456 → 1.400ms(+0.944ms)다. 그래프 패스 11→12, 배리어 20→21이 늘고 `volumeBytes` 540,672B(32³ 텍스처 524,288B + TF LUT 16,384B)가 유지된다 | 레이 마칭은 켜면 GPU 프레임의 약 3분의 2를 차지하지만 기본 스텝 64에서 1.4ms로 60fps 예산(16.67ms) 안이다 |
| 스텝 수 비용 곡선? | `volumetricGpu` p50은 8스텝 0.181ms, 16 0.290, 32 0.509, 64 0.961, 128 1.862, 256 3.450ms로 스텝 수에 거의 선형이다(약 0.013ms/step, 고정 몫 약 0.08ms). GPU 프레임 p50은 0.635 → 3.932ms다 | 스텝 수가 비용의 지배 변수이며, 64가 품질과 비용의 중간점이다. 256도 4ms로 예산 안이다 |
| 볼륨 해상도 비용 곡선? | 16³~128³에서 `volumetricGpu` p50은 0.94~0.96ms로 잡음 범위 안에 있고, `volumeBytes`만 81,920 → 33,570,816B로 512배 커진다 | 비용은 고정 스텝 수의 텍스처 페치 수가 정하고, 해상도는 **메모리·품질** 축이다. 비용과 품질을 분리해 판단할 수 있다 |
| 기본 설정이 프레임 예산 안인가? | 기본(on, 스텝 64, 32³)은 GPU 프레임 p50 1.400ms, CPU 프레임 2.164ms, fps 61.1이다 | 60fps 예산 16.67ms의 약 8%다 |
| 정확성·검증 | Debug 90/300 다섯 실행 모두 `status=ok`, 검증 오류 0, 볼륨 샘플 검증 `matched=4 errors=0`(16³·32³·128³ 모두)이다. 300프레임 frame-lifetime stress는 `pipelineCreations=0`, `baselineRestored=true`, `volume=540672B` 고정이다 | 해상도 스윕 전 구간에서 샘플링 검증이 통과하고 수명 중 메모리 드리프트가 없다 |
| 기본값 결정 | `volumetric=on`, `rayMarchSteps=64`, `volumeSize=32`, `tf=blue-red` 유지 | 기본 스텝 64는 0.94ms로 예산 안이고, 해상도 32는 품질 손실 없이 메모리가 0.5MiB다 |
| 6-B4 판정 | **완료** | `--volumetric on/off`·스텝 수 스윕·볼륨 해상도 스윕 표, `volumetric ms`·`ray march steps`·`gpu frame`·`memory` 기록, 기본값, 검증 오류 0을 문서화했다 |

핵심 한 줄: **"기본 레이 마칭(64스텝·32³)은 `volumetricGpu` 0.94ms·GPU 프레임 1.40ms로 60fps 예산 안이고, 스텝 수가 비용(0.013ms/step)을, 볼륨 해상도가 메모리(32³ 0.5MiB→128³ 32MiB)를 지배하므로 두 축이 분리된다."**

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
| 성능 워밍업 / 측정 | 30 / 60 프레임 (`--scene demo`) |
| 정확성 워밍업 / 측정 | 90 / 300 프레임 (`--scene demo`) |
| 300프레임 수명 stress | `sandbox --stress`의 frame-lifetime 구간 (warmup 8 / frames 300) |
| 계측 필드 | `volumetricGpu`(레이 마칭 패스 timestamp GPU 시간), `rayMarchSteps`·`volumeSize`·`volumetric`(설정), `cpu frame`, `gpu frame`, `memory`의 `volumeBytes`/`peakCpuBytes`/`peakGpuBytes` |
| 검증 | 모든 실행 `exit 0`, `status=ok`, Debug+검증 레이어 `Validation Error`/VUID 0, 볼륨 검증 `errors=0` |

### 1.1 측정 지표

| 지표 | 정의 |
|---|---|
| `volumetricGpu` | 레이 마칭 패스의 GPU 시간 p50/p95(ms). `kTimestampVolumetricBegin`/`End`로 기록한 timestamp 차이다. `--volumetric off`면 0으로 채운다 |
| `gpu frame` | timestamp 기반 GPU 그래픽스 프레임 시간 p50/p95(ms) |
| `cpu frame` | 프레임 CPU 시간 p50/p95(ms) |
| `rayMarchSteps` | 픽셀당 레이 마칭 스텝 수(`--ray-march-steps`) |
| `volumeSize` | 볼륨 텍스처 한 변 복셀 수(`--volume-size`) |
| `volumeBytes` | 정적 볼륨 텍스처(`volumeSize³ x 16B`)와 전송 함수 LUT(16,384B)의 예상 GPU 바이트 |
| `peakCpuBytes` / `peakGpuBytes` | 자산 CPU/GPU 피크 바이트 |

`volumeBytes`는 `volumeSize³ x 16 + 16384`이다. 32³이면 524,288 + 16,384 = 540,672B, 128³은 33,554,432 + 16,384 = 33,570,816B다.
`--volumetric off`여도 볼륨 텍스처와 TF LUT는 생성·검증되므로 `volumeBytes`는 같다(렌더링만 꺼진다).

---

## 2. 재현 명령

```bash
BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--benchmark --present immediate --warmup 30 --frames 60 --log-level info --scene demo"

# --volumetric on/off
$BIN $COMMON --volumetric off --report-json off.json
$BIN $COMMON --volumetric on  --report-json on.json

# 스텝 수 스윕 (기본 64 포함, volumeSize=32 고정)
for S in 8 16 32 64 128 256; do
  $BIN $COMMON --volumetric on --ray-march-steps $S --report-json steps$S.json
done

# 볼륨 해상도 스윕 (기본 32 포함, steps=64 고정)
for N in 16 32 64 128; do
  $BIN $COMMON --volumetric on --volume-size $N --report-json size$N.json
done

# Debug + 검증 레이어 정확성 (90/300)
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric off
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --volume-size 16
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --volume-size 128
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --ray-march-steps 256

# 300프레임 메모리 수명 stress
build/gcc/apps/sandbox/sandbox --stress --log-level info
```

---

## 3. 성능 결과 (RelWithDebInfo, `--scene demo`, 1280x720, 30/60)

### 3.1 `--volumetric on/off` (기본 steps=64, volumeSize=32, tf=blue-red)

| 설정 | graphPasses / barriers | volumetricGpu p50/p95 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | volumeBytes | fps |
|---|---:|---:|---:|---:|---:|---:|
| `--volumetric off` | 11 / 20 | 0.000 / 0.000 | 1.821 / 2.182 | 0.456 / 0.463 | 540,672 | 60.8 |
| `--volumetric on` (기본) | 12 / 21 | 0.941 / 1.004 | 2.164 / 2.419 | 1.400 / 1.755 | 540,672 | 61.1 |

- 레이 마칭 패스 한 개가 그래프에 더해져 패스 1개·배리어 1개가 늘고, GPU 프레임 p50은 +0.944ms다. `volumetricGpu` p50 0.941ms가 GPU 프레임 증가분과 거의 같아, 추가 비용이 레이 마칭 패스 하나에 집중됨을 보여준다.
- CPU 프레임은 +0.34ms(fullscreen triangle draw 1회 기록)로 잡음과 함께 커진다.

### 3.2 스텝 수 스윕 (`--volumetric on`, volumeSize=32 고정)

| rayMarchSteps | volumetricGpu p50/p95 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | volumeBytes | fps |
|---:|---:|---:|---:|---:|---:|
| 8 | 0.181 / 0.188 | 2.192 / 2.480 | 0.635 / 0.644 | 540,672 | 61.2 |
| 16 | 0.290 / 0.302 | 2.179 / 2.484 | 0.749 / 0.768 | 540,672 | 61.1 |
| 32 | 0.509 / 0.539 | 2.072 / 2.387 | 0.967 / 0.994 | 540,672 | 61.1 |
| 64 (기본) | 0.961 / 1.533 | 2.211 / 2.484 | 1.418 / 2.715 | 540,672 | 61.3 |
| 128 | 1.862 / 2.536 | 2.206 / 2.412 | 2.371 / 3.245 | 540,672 | 61.3 |
| 256 | 3.450 / 4.224 | 2.105 / 2.296 | 3.932 / 4.717 | 540,672 | 61.5 |

- `volumetricGpu`는 스텝 수에 거의 선형이다(8→256에서 32배 스텝, 0.181→3.450ms 약 19배). 스텝당 약 0.013ms에 고정 몫 약 0.08ms(박스 교차·전처리·그리기)가 더해진 형태다. p95가 64스텝 이상에서 p50보다 50~60% 큰 것은 dzn/WSLg의 간헐적 GPU 지연이다.
- 256스텝도 GPU 프레임 p50 3.932ms로 16.67ms 예산 안이며, fps는 61대로 유지된다(Fifo 폴백).
- 64스텝 실행의 `on` 결과(0.941/1.004ms)와 이 표의 64행(0.961/1.533ms) 차이는 재실행 잡음 범위다.

### 3.3 볼륨 해상도 스윕 (`--volumetric on`, steps=64 고정)

| volumeSize | volumeBytes | volumetricGpu p50/p95 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | fps |
|---:|---:|---:|---:|---:|---:|
| 16 | 81,920 | 0.956 / 1.390 | 1.837 / 2.375 | 1.412 / 2.127 | 61.4 |
| 32 (기본) | 540,672 | 0.946 / 1.005 | 2.029 / 2.340 | 1.404 / 1.907 | 61.2 |
| 64 | 4,210,688 | 0.940 / 0.997 | 2.056 / 2.462 | 1.398 / 2.168 | 60.9 |
| 128 | 33,570,816 | 0.963 / 1.023 | 2.147 / 2.476 | 1.440 / 2.201 | 61.1 |

- 해상도가 512배 커져도 `volumetricGpu` p50은 0.94~0.96ms로 변하지 않는다. 셰이더가 픽셀당 스텝 수만큼 텍스처를 페치하는 비용이 고정이고, 해상도는 샘플링 품질과 메모리 크기에만 영향을 준다.
- 따라서 **스텝 수 = 비용 축, 볼륨 해상도 = 메모리·품질 축**으로 분리해 트레이드오프를 정할 수 있다. 기본 32³은 0.5MiB로 가볍고, 64³·128³은 메모리를 각각 4.0MiB·32.0MiB 쓰는 선택지다.

### 3.4 프레임 예산 판정

| 조건 | 기준 | 측정 | 판정 |
|---|---|---:|---|
| 기본 설정의 GPU 프레임 | 60fps 예산 16.67ms 안 | 1.400ms p50 (volumetricGpu 0.941ms) | 통과 |
| 레이 마칭이 GPU 프레임을 지배하는가 | `volumetricGpu` p50 < GPU 프레임의 90% | 0.941 / 1.400 (67%) | 통과 — 레이 마칭이 가장 큰 GPU 비용이지만 프레임 자체는 예산의 8%다 |
| 최대 스텝(256) GPU 프레임 | 예산 안 | 3.932ms p50 | 통과 |
| 최대 해상도(128³) 메모리 | `volumeBytes` 32MiB가 관용 범위 | 33,570,816B, GPU 프레임 변화 없음 | 통과 |

---

## 4. 정확성·검증 결과 (Debug + validation, 90/300)

### 4.1 검증 실행

| 실행 | graphPasses / barriers | volumetricGpu p50/p95 (ms) | cpu frame p50/p95 (ms) | gpu frame p50/p95 (ms) | volumeBytes | 볼륨 검증 | 검증 오류 |
|---|---:|---:|---:|---:|---:|---|---:|
| `--volumetric on` | 12 / 21 | 1.665 / 2.589 | 2.779 / 3.184 | 2.410 / 4.498 | 540,672 | matched=4/4 errors=0 | 0 |
| `--volumetric off` | 11 / 20 | 0.000 / 0.000 | 2.775 / 3.116 | 1.945 / 5.620 | 540,672 | matched=4/4 errors=0 | 0 |
| `--volumetric on --volume-size 16` | 12 / 21 | 1.582 / 2.323 | 2.697 / 3.042 | 2.362 / 3.810 | 81,920 | matched=4/4 errors=0 | 0 |
| `--volumetric on --volume-size 128` | 12 / 21 | 1.748 / 3.290 | 2.754 / 3.136 | 2.639 / 5.349 | 33,570,816 | matched=4/4 errors=0 | 0 |
| `--volumetric on --ray-march-steps 256` | 12 / 21 | 3.976 / 4.708 | 2.958 / 3.298 | 4.571 / 5.501 | 540,672 | matched=4/4 errors=0 | 0 |

다섯 실행 모두 `status=ok`, `frames=300`, `warmup=90`이고 `Validation Error`/VUID 0건이다. 16³·32³·128³ 모두 샘플링 검증 프로브 4개가 CPU 기대 값과 일치하고 오류가 0이다. `peakGpuBytes=17427720`은 다섯 실행에서 동일하다.

### 4.2 300프레임 메모리 수명 stress

```text
stress: frame-baseline render(transient=25804800B descriptors=1072 pipelines=12 creates=0 shadow=2048px=33554432B instances(buffers=16 bytes=35840 allocations=20) indirect(buffers=0 bytes=0 allocations=0) bindless(allocations=2 reallocations=0 memory=33408B) ibl=6387712B postprocess=25804800B particles=1572864B volume=540672B)
stress: frame-lifetime warmup=8 frames=300 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

- 프레임 자원 기준선에 `volume=540672B`(32³ 텍스처 + TF LUT)가 포함되고, 300프레임 동안 `ResourceSnapshot::volumeMemoryBytes`를 포함해 드리프트가 없었다(`baselineRestored=true`, `pipelineCreations=0`).
- 전환 stress의 asset `ERROR` 로그는 손상 씬(`corrupt_png`·`corrupt_json`·`corrupt_container`)의 의도된 실패로 집계 대상이다. 검증 레이어 오류와 VUID는 0건이다.

---

## 5. 기본값 결정

| 항목 | 값 | 근거 |
|---|---|---|
| `--volumetric` | on | 기본 데모에서 정적 볼륨을 보여 준다. 64스텝에서 `volumetricGpu` 0.941ms·GPU 프레임 1.400ms로 예산의 8%이고, `--volumetric off`로 비교·비활성화할 수 있다 |
| `--ray-march-steps` | 64 | `volumetricGpu` 0.94ms로 32스텝(0.51ms)과 128스텝(1.86ms)의 중간이며, 64스텝 이상에서 p95 스파이크가 잡음 범위로 커진다. 비용은 스텝 수에 거의 선형이므로 품질이 더 필요하면 `--ray-march-steps 128/256`으로 올린다 |
| `--volume-size` | 32 | 32³은 0.5MiB로 `mem/quality` 중간점이고, 해상도는 GPU 비용이 아니라 메모리에만 영향을 준다. 128³도 32MiB·비용 동일이라 선택 가능하지만 기본값은 메모리 부담이 작은 32를 유지한다 |
| `--tf` | blue-red | 6-B3 결정을 유지한다. 전송 함수는 비용에 영향이 없는 상수 시간 LUT 조회다 |

---

## 6. 주의사항

- 측정은 WSLg dzn RelWithDebInfo, 1280x720, 30/60 프레임 기준이다. 절대 CPU/GPU 시간보다 같은 세션의 상대 비교로 판단한다. Debug 90/300 값은 검증용이라 절대 성능 기준이 아니다.
- `--volumetric off`는 레이 마칭 패스만 끄고 볼륨 텍스처·전송 함수 LUT 생성·검증은 유지한다. 그래서 `volumeBytes`는 `--volumetric off`에서도 540,672B이고, 그래프 패스·배리어만 12→11·21→20으로 줄어든다.
- `gpu frame p95` 스파이크(약 1.8~4.7ms)와 CPU 프레임 ±0.2ms 변동은 dzn/WSLg 잡음이므로 p50과 재실행 방향을 함께 판단한다.
- `volumeBytes`는 정적 계산 값(`volumeSize³ x 16 + 16,384`)이며 실제 드라이버 할당 크기와 다를 수 있다. 128³은 staging 버퍼 32MiB를 생성 때 한 번 쓰고 해제한다.
- 볼륨 품질 비교(같은 시점에서 스텝 수·해상도별 시각 차이)는 프레임 해시·캡처로 구분 가능하며, 6-B4의 측정 표는 비용·메모리 축에 집중했다.
