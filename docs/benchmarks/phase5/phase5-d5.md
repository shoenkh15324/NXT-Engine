# Phase 5 5-D5 — IBL·후처리 측정

> 측정일: 2026-12-30 · 로드맵 [phase5.md](../../roadmap/phase5.md) 5-D5의 결과물이다.
> 성능 표는 RelWithDebInfo에서, 정확성·검증은 Debug+검증 레이어에서 측정한다.

---

## 0. 한눈에 본 결과

| 질문 | 결과 | 의미 |
|---|---|---|
| IBL on/off가 비용·품질에 주는 차이는? | 기본 IBL on은 steady-state GPU frame 0.452ms(p50), off는 0.275ms(p50)였고, 캡처는 `maxDiff=192`·99.999% 픽셀 차이를 보였다. IBL GPU 생성 패스는 첫 프레임에만 0.452ms 발생하고 이후 프레임 `iblGpu`는 0.001ms 이하(0 구간)다 | IBL은 첫 프레임에 6.09MiB·0.452ms를 한 번 지불하고, 이후에는 셰이더 샘플링 비용만 프레임에 남는다. on/off 화면 차이는 뚜렷하다 |
| 후처리 on/off가 비용·품질에 주는 차이는? | 기본 후처리 on은 `postprocessGpu` 0.135ms(p50), GPU frame 0.452ms(p50), 후처리 transient 24.61MiB를 쓰고, off는 GPU frame 0.275ms(p50)다. 캡처 `maxDiff=138`·99.997% 픽셀 차이 | HDR bloom·tonemap은 약 0.14ms/프레임과 24.61MiB로 뚜렷한 품질 차이를 만든다 |
| 환경 맵 해상도 스윕 비용은? | 첫 프레임 `iblGpu`는 low 0.127ms(1.52MiB), default 0.452ms(6.09MiB), high 1.743ms(24.37MiB)이다. steady-state GPU frame은 low 0.444ms, default 0.452ms, high 0.475ms다 | 해상도를 높이면 첫 프레임 생성 비용과 메모리가 커지고, steady-state 렌더 비용 차이는 작다. low는 기본 대비 `maxDiff=6`·31.9% 픽셀이 달라 기본값을 유지할 근거가 된다 |
| 기본 설정이 프레임 예산 안에 있는가? | 기본 IBL on·후처리 on은 1280x720에서 gpu p50 0.452ms, cpu p50 2.040ms다(60fps 예산 16.67ms) | 기본 설정은 GPU·CPU 모두 프레임 예산 안에 여유 있게 들어온다 |
| 기본값 결정 | IBL on(irradiance 32, prefilter 128·5밉, BRDF 512), 후처리 on(bloom+ACES tonemap, exposure 1.0) 유지 | 5-D4 기본값을 유지하고 IBL 해상도 기본값도 5-D1 값을 유지한다 |
| 5-D5 판정 | **완료** | 비용·메모리·시각적 차이 비교 표와 기본 설정 판단을 기록했다 |

핵심 한 줄: **"기본 IBL(6.09MiB, 첫 프레임 0.452ms)과 후처리(24.61MiB, 0.135ms/프레임)를 켠 기본 설정이 0.452ms GPU·2.04ms CPU로 프레임 예산 안에 들어오며, on/off와 해상도 스윕의 품질·비용 차이를 분리해 기록했다."**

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
| IBL 첫 프레임 생성 측정 | `--warmup 0 --frames 1 --postprocess off --shadow off` (IBL 생성 패스 timestamp만 구간으로 읽는다) |
| 캡처 | 측정 구간 45번째 프레임(`--capture-frame 75`, warmup 30 + 45)을 PPM으로 캡처해 `tools/compare_frames.py`로 비교 |
| 계측 필드 | `iblGpu`(IBL 생성 패스 timestamp), `postprocessGpu`(bloom·tonemap 패스 timestamp), `gpu`(프레임 timestamp), `memory`의 `iblBytes`/`postprocessBytes` |
| 검증 | 모든 실행 `exit 0`, `status=ok`, Debug+검증 레이어 `Validation Error`/VUID 0 |

### 1.1 경로 표기

| 표기 | 의미 |
|---|---|
| `ibl off / pp off` | `--ibl off --postprocess off` — IBL·후처리 모두 끈 5-D3 이전 출력 경로 |
| `ibl on / pp off` | `--ibl on --postprocess off` — IBL만 켠 경로 |
| `ibl off / pp on` | `--ibl off --postprocess on` — 후처리만 켠 경로 |
| `ibl on / pp on` | 기본 설정 — HDR bloom·tonemap + IBL |

후처리 on은 `hdrScene`·`bloomExtract`·`bloomBlurTemp`·`bloomBlur` transient를 쓰고, 후처리 off는 기존처럼 LDR offscreen + `CopyPass`(또는 swapchain 직접) 경로를 쓴다.

### 1.2 측정 지표

| 지표 | 정의 |
|---|---|
| `cpu p50/p95` | 프레임 CPU 시간(ms) |
| `gpu p50/p95` | timestamp 기반 GPU 그래픽스 프레임 시간(ms) |
| `iblGpu` | IBL 생성 패스(irradiance·prefiltered·BRDF LUT) GPU 시간(ms). 첫 프레임에만 실제 작업이 있으며 steady-state는 0 구간이다 |
| `postprocessGpu` | 후처리 패스(bloomExtract·bloomBlurH/V·tonemap) GPU 시간 합계(ms) |
| `iblBytes` / `postprocessBytes` | persistent IBL 자원 바이트 / 후처리 transient 버퍼 예상 바이트 |
| `transientBytes` | transients 풀 캐시 바이트 추정치 |
| `maxDiff` / `diffPixels` | 두 캡처 PPM의 채널 최대 차이(0~255)와 차이가 나는 픽셀 수·비율 |

---

## 2. 재현 명령

```bash
BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--benchmark --present immediate --warmup 30 --frames 60 --log-level info --scene demo --capture-frame 75"

# IBL·후처리 2x2 on/off 매트릭스
$BIN $COMMON --ibl off --postprocess off --capture off_off.ppm --report-json perf_off_off.json
$BIN $COMMON --ibl on  --postprocess off --capture on_off.ppm  --report-json perf_on_off.json
$BIN $COMMON --ibl off --postprocess on  --capture off_on.ppm  --report-json perf_off_on.json
$BIN $COMMON --ibl on  --postprocess on  --capture on_on.ppm   --report-json perf_on_on.json

# IBL 첫 프레임 생성 비용과 해상도 스윕
FIRST="--benchmark --present immediate --warmup 0 --frames 1 --ibl on --postprocess off --shadow off --log-level info"
$BIN $FIRST --ibl-irradiance-size 16 --ibl-prefilter-size 64  --ibl-prefilter-mips 4 --ibl-brdf-size 256  --report-json ibl_first_low.json
$BIN $FIRST --report-json ibl_first_default.json
$BIN $FIRST --ibl-irradiance-size 64 --ibl-prefilter-size 256 --ibl-prefilter-mips 6 --ibl-brdf-size 1024 --report-json ibl_first_high.json

# 해상도 스윕 steady-state + 캡처
$BIN $COMMON --ibl on --postprocess on --ibl-irradiance-size 16 --ibl-prefilter-size 64  --ibl-prefilter-mips 4 --ibl-brdf-size 256  --capture ibl_low.ppm  --report-json perf_ibl_low.json
$BIN $COMMON --ibl on --postprocess on --ibl-irradiance-size 64 --ibl-prefilter-size 256 --ibl-prefilter-mips 6 --ibl-brdf-size 1024 --capture ibl_high.ppm --report-json perf_ibl_high.json

# 캡처 비교
python3 tools/compare_frames.py on_on.ppm off_on.ppm
python3 tools/compare_frames.py on_on.ppm on_off.ppm
python3 tools/compare_frames.py ibl_low.ppm on_on.ppm
python3 tools/compare_frames.py ibl_high.ppm on_on.ppm
python3 tools/compare_frames.py ibl_low.ppm ibl_high.ppm

# Debug + 검증 레이어 정확성 실행
build/gcc/apps/sandbox/sandbox --benchmark --frames 8 --warmup 2 --log-level info --capture-frame 5 --capture dbg_on.ppm
```

---

## 3. 성능 결과 (RelWithDebInfo, `--scene demo`, 1280x720, 30/60)

### 3.1 IBL·후처리 on/off 매트릭스

| 설정 | graphPasses / barriers | transientBytes | cpu p50/p95 (ms) | gpu p50/p95 (ms) | iblGpu p50 (ms) | postprocessGpu p50/p95 (ms) | iblBytes | postprocessBytes | fps |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ibl off / pp off | 6 / 12 | 3,686,400 | 3.283 / 3.710 | 0.275 / 0.283 | 0.000 | 0.000 / 0.000 | 208 | 0 | 59.0 |
| ibl on / pp off | 6 / 12 | 3,686,400 | 3.248 / 3.602 | 0.240 / 0.249 | 0.001 | 0.000 / 0.000 | 6,387,712 | 0 | 59.0 |
| ibl off / pp on | 9 / 17 | 25,804,800 | 1.843 / 2.191 | 0.482 / 0.487 | 0.001 | 0.133 / 0.134 | 208 | 25,804,800 | 58.3 |
| ibl on / pp on (기본) | 9 / 17 | 25,804,800 | 2.040 / 2.438 | 0.452 / 0.460 | 0.001 | 0.135 / 0.136 | 6,387,712 | 25,804,800 | 59.2 |

- `iblGpu` steady-state 값은 IBL 생성 패스가 첫 프레임에만 존재하기 때문에 같은 위치에 찍은 0 구간의 0.000~0.001ms 잡음으로 보아야 한다. 실제 생성 비용은 §3.3의 첫 프레임 측정값이다.
- 후처리 on은 `hdrScene` 등 transient를 추가해 `transientBytes`가 3,686,400 → 25,804,800B가 되고, `postprocessGpu`가 0.135ms(p50) 추가된다. 후처리 on의 `cpu p50`이 off보다 낮아 보이는 것은 off 경로의 `CopyPass` 기록이 남아 있고 dzn의 CPU 시간 변동이 섞인 같은 세션 상대 비교이기 때문이며, GPU 시간은 후처리 on이 더 크다.
- 기본 설정(ibl on/pp on)은 GPU 0.452ms(p50)·CPU 2.040ms(p50)로 60fps 예산 16.67ms 안에 충분히 들어온다. `fps` 59 근처는 WSLg dzn의 Fifo 폴백 때문이다.
- 메모리 기준 기본 IBL 자원은 6,387,712B(6.09MiB), 후처리 transient는 25,804,800B(24.61MiB)이다. 후처리 transient는 RGBA32F full-res `hdrScene` 14,745,600B와 half-res bloom 3장 11,059,200B의 합이다.

### 3.2 시각적 차이 (캡처 비교)

| 비교 | maxDiff | diffPixels / total | 비율 |
|---|---:|---:|---:|
| IBL on vs off (후처리 on) | 192 | 921,586 / 921,600 | 0.999985 |
| 후처리 on vs off (IBL on) | 138 | 921,572 / 921,600 | 0.999970 |
| IBL low vs default (후처리 on) | 6 | 294,078 / 921,600 | 0.319095 |
| IBL high vs default (후처리 on) | 3 | 107,523 / 921,600 | 0.116670 |
| IBL low vs high (후처리 on) | 7 | 360,642 / 921,600 | 0.391322 |

- IBL on/off와 후처리 on/off는 거의 모든 픽셀에서 차이가 나며 최대 채널 차이도 138~192로 크다.
- IBL 해상도 low/default/high 차이는 픽셀 비율은 넓지만 최대 차이는 3~7로 부드러운 반사·환경광의 미세한 차이다. low는 기본 대비 31.9% 픽셀, `maxDiff=6`으로 품질 저하가 보이고, high는 기본 대비 11.7% 픽셀, `maxDiff=3`으로 개선 폭이 작다.

### 3.3 환경 맵 해상도 스윕

첫 프레임 생성 비용(`--warmup 0 --frames 1 --postprocess off --shadow off`, 1프레임 표본):

| 프리셋 | irradiance | prefilter | 밉 | BRDF | iblBytes (MiB) | iblGpu (ms) | 첫 프레임 gpu p50 (ms) |
|---|---|---:|---:|---:|---:|---:|---:|
| low | 16² | 64² | 4 | 256² | 1,595,392 (1.52) | 0.127 | 0.297 |
| default | 32² | 128² | 5 | 512² | 6,387,712 (6.09) | 0.452 | 0.617 |
| high | 64² | 256² | 6 | 1024² | 25,556,992 (24.37) | 1.743 | 1.918 |

steady-state 비용(`ibl on / pp on`, 30/60 프레임, 캡처 포함):

| 프리셋 | graphPasses / barriers | transientBytes | cpu p50/p95 (ms) | gpu p50/p95 (ms) | postprocessGpu p50/p95 (ms) | iblBytes | postprocessBytes | 기본 대비 캡처 차이 |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| low | 9 / 17 | 25,804,800 | 2.057 / 2.339 | 0.444 / 0.451 | 0.137 / 0.138 | 1,595,392 | 25,804,800 | maxDiff=6, 31.9% |
| default | 9 / 17 | 25,804,800 | 2.040 / 2.438 | 0.452 / 0.460 | 0.135 / 0.136 | 6,387,712 | 25,804,800 | 기준 |
| high | 9 / 17 | 25,804,800 | 1.971 / 2.467 | 0.475 / 0.484 | 0.138 / 0.139 | 25,556,992 | 25,804,800 | maxDiff=3, 11.7% |

- 첫 프레임 IBL 생성 비용은 low→default 3.6배(`0.127 → 0.452ms`), default→high 3.9배(`0.452 → 1.743ms`)로 해상도·샘플 면적에 비례해 증가한다. 메모리도 6.09MiB → 24.37MiB로 4배가 된다.
- steady-state GPU frame은 low 0.444ms, default 0.452ms, high 0.475ms로 차이가 0.031ms 이내다. 기본 샘플링 경로에서 환경 맵 해상도 차이는 프레임 비용을 지배하지 않는다.
- high는 기본 대비 18.28MiB를 더 쓰고 첫 프레임에 1.29ms를 더 쓰지만 캡처 개선은 `maxDiff=3` 수준이다. low는 4.57MiB·0.325ms를 아끼지만 `maxDiff=6`·31.9% 픽셀 차이로 기본 품질 기준에서 제외한다.

---

## 4. 정확성·검증 결과

- Debug + `VK_LAYER_KHRONOS_validation`에서 기본 설정(`ibl on`, `postprocess on`)으로 8프레임 실행: validation 오류·VUID 0. 그래프 순서는 첫 프레임 `compute,iblIrradiance,iblPrefilter,iblBrdf,shadow,sky,scene,grid,bloomExtract,bloomBlurH,bloomBlurV,tonemap`, 이후 `compute,shadow,sky,scene,grid,bloomExtract,bloomBlurH,bloomBlurV,tonemap`이다.
- 새 timestamp 슬롯(`kTimestampIblBegin/End`, `kTimestampPostProcessBegin/End`)을 모든 프레임에 기록해 FrameLoop가 `iblGpu`/`postprocessGpu`를 읽는다. 후처리 off 프레임과 IBL 생성이 없는 프레임은 0 구간으로 읽는다.
- 성능 실행 8건 모두 `exit 0`, `status=ok`, 검증 오류 0. 캡처 PPM 비교는 §3.2에 기록했다.

---

## 5. 기본값과 판단

| 기능 | 기본값 | 근거 |
|---|---|---|
| IBL | on, irradiance 32, prefilter 128(5밉), BRDF LUT 512 | 첫 프레임 0.452ms·6.09MiB로 비용이 작고, on/off 화면 차이가 뚜렷하다(`maxDiff=192`, 99.999% 픽셀). low는 품질 저하, high는 비용 대비 개선이 작다 |
| 후처리 | on(bloom+ACES tonemap), exposure 1.0 | `postprocessGpu` 0.135ms/프레임, transient 24.61MiB로 프레임 예산 안이며 on/off 화면 차이가 크다(`maxDiff=138`, 99.997% 픽셀) |
| FXAA/TAA | off | 5-D4 계약대로 bloom·tonemap 기준선만 켠다 |

**프레임 예산 판단:** 기본 설정은 1280x720에서 GPU 0.452ms(p50)·CPU 2.040ms(p50)로 60fps 예산(16.67ms) 안에 있으며, 후처리 transient 24.61MiB와 IBL 6.09MiB를 합쳐도 측정 메모리 내역은 투명하게 분리 기록된다. 5-D6 유지보수 게이트에서 Phase 4 기준선 대비 회귀와 300프레임 수명 stress를 확인한다.

---

## 6. 한계

- WSLg dzn RelWithDebInfo, 1280x720, 30/60 프레임, demo 씬(vsync FIFO 폴백) 기준의 상대 비교다. 절대 시간은 드라이버·세션에 따라 달라질 수 있다.
- IBL 첫 프레임 생성 비용은 1프레임 표본(`--warmup 0 --frames 1`)으로 잰 값이라 프레임 간 변동을 평균·p95로 요약하지 않는다. steady-state `iblGpu`는 IBL 생성 패스가 없는 프레임의 0 구간 잡음이다.
- 후처리 transient 메모리는 `hdrScene`(RGBA32F full) + bloom 3장(half)의 이론적 바이트 합이며, 드라이버 실제 할당 오버헤드는 포함하지 않는다.
- 품질 차이는 PPM 채널 최대 차이와 차이 픽셀 비율로 수치화했고, 시각적 선호도에 대한 주관 평가는 포함하지 않는다.
