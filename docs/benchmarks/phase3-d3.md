# Phase 3 3-D3 — 비용과 회귀 비교

> 측정일: 2026-12-13
>
> 이 문서는 [phase3.md](../roadmap/phase3.md) 3-D3의 산출물이다. 같은 메시의 2D(정사영)·
> 3D(원근)·카메라 이동 중 표시를 비교하고, worker 수·업로드 예산·콘텐츠 크기를 바꿔
> 비용을 분리한다. 화면 동일성은 프레임 해시로 판정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 2D와 3D의 비용은 다른가? | draws 2로 동일, gpu p50 1.644ms → 1.683ms | 정사영은 행렬 교체일 뿐 비용 항목이 아니다 |
| 카메라 이동 중 표시는 비싼가? | cpu p50 0.228ms, gpu p50 1.747ms | 행렬 재계산 비용은 측정 한계 아래 |
| worker 1개가 더 저렴한가? | cpu p50 0.188ms (자동 12개보다 낮음) | 오브젝트 3개에서는 동기화 오버헤드가 앞선다 |
| 업로드 예산 1/4은 영향을 주는가? | 해시·비용 모두 무차이 | 이 씬의 스테이징은 208B라 예산과 무관하다 |
| 콘텐츠를 줄이면 빨라지는가? | mesh1 draws 1, gpu p50 1.757ms | 쿼드 1~2개 차이는 고정비 아래에 묻힌다 |
| 기존 삼각형 모드는 회귀가 없는가? | draws **65025** (Phase 1 기준선과 동일) | 절대 시간은 환경이 달라 비교하지 않는다 |

핵심 한 줄: **"투영 방식·카메라 이동·실행 전략은 이 씬의 비용을 거의 바꾸지 않는다.
측정 대상을 가르는 것은 draw 수와 래스터라이저뿐이다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux (WSLg) |
| GPU | llvmpipe (LLVM 20.1.2, 256 bits, Cpu) — Vulkan 소프트웨어 래스터라이저 |
| 빌드 | GCC, C++20, RelWithDebInfo (`gcc-bench` 프리셋) |
| 검증 레이어 | OFF (성능 측정). 정확성은 Debug 실행 결과를 인용한다(§6) |
| 해상도 / swapchain | 1280x720 / images=4, `B8G8R8A8Srgb` |
| present 요청 | immediate (드라이버가 Fifo로 폴백) |
| 워밍업 / 측정 | 60 / 300 프레임, 설정마다 3회 반복 |
| 콘텐츠 | `tests/fixtures`, `--mesh` 3개 (`uv_quad.gltf`, `uv_quad_jpeg.gltf`, `uv_quad.gltf`) |
| 카메라 | 기본 eye=(0,0,4), target=(0,0,0), up=+Y, FOV 60°, near 0.1, far 100 |

`--mesh` 3개는 이미 측정용으로 배치되어 있다 (`apps/sandbox/scene.cpp`).

- 0번: x=-0.5, z=-2.0 — 화면 왼쪽·가까이
- 1번: x=0.2, z=-3.5 — 화면 가운데·멀리, 0번과 화면에서 겹친다
- 2번: x=22 — 프러스텀 밖

> present가 Fifo로 폴백되어 **fps는 처리량 지표가 아니다.** 이 문서의 판정은
> `cpu p50/p95`, `gpu p50/p95`, `draws`, 프레임 해시로 한다. 원본 JSON은
> `build/phase3-d3/raw/`에 설정×회차로 남긴다(gitignore 대상).

---

## 2. 지표와 측정 명령

지표 정의는 [phase3-c4.md](phase3-c4.md) §2와 같다. `draws`는 마지막 측정 프레임의
draw call 수이고, `gpu`는 timestamp query로 잰 GPU 프레임 시간이다. 화면 동일성은
벤치마크와 별도로 `--capture-frame 359`에서 캡처한 프레임 해시로 판정한다.

```bash
cmake --preset gcc-bench
cmake --build build/gcc-bench -j

BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--content tests/fixtures \
  --mesh texture/uv_quad.gltf \
  --mesh texture/uv_quad_jpeg.gltf \
  --mesh texture/uv_quad.gltf \
  --benchmark --warmup 60 --frames 300 --log-level info --present immediate"

# 3D 기준 / 2D(정사영) / 카메라 이동 중
$BIN $COMMON --report-json base3d.json
$BIN $COMMON --view 2d --report-json view2d.json
$BIN $COMMON --camera-motion move --report-json cammove.json

# 실행 전략과 콘텐츠 크기
$BIN $COMMON --workers 1 --report-json workers1.json
$BIN $COMMON --upload-bytes 1048576 --report-json upload1m.json

# 메시 1개 / 기존 삼각형 모드 회귀
$BIN --content tests/fixtures --mesh texture/uv_quad.gltf \
  --benchmark --warmup 60 --frames 300 --log-level info --present immediate
$BIN --objects 100000 --benchmark --warmup 60 --frames 300 \
  --log-level info --present immediate --report-json objects100k.json
```

설정마다 3회 반복하고, 표의 값은 3회의 중앙값이다. 화면 해시는 같은 조건에
`--capture-frame 359 --capture <파일>`을 더한 별도 실행에서 잰다. `--view 2d`는
정사영 높이를 eye–target 거리에서 원근 구도와 같게 계산하므로 두 화면은 같은
구도에서 투영만 다릅니다.

---

## 3. 결과

### 3.1 투영 방식: 3D vs 2D

| 설정 | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|
| 3D (기본) | 2 | **0.221ms** | 0.328ms | **1.644ms** | 1.994ms |
| 2D (`--view 2d`) | 2 | **0.223ms** | 0.334ms | **1.683ms** | 2.050ms |

- draw 수가 같고 비용 차이(0.04ms)는 반복 편차 범위입니다.
- 정사영은 원근 행렬을 정사영 행렬로 바꾸는 것뿐이며, 래스터 작업량은 구도가
  같으면 거의 같습니다. 화면 해시는 의도대로 다릅니다(§6).

### 3.2 카메라 이동 중 표시

| 설정 | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|
| 고정 카메라 | 2 | **0.221ms** | 0.328ms | **1.644ms** | 1.994ms |
| `--camera-motion move` | 2 | **0.228ms** | 0.340ms | **1.747ms** | 2.023ms |

- 매 프레임 카메라를 움직여도 행렬 재계산 비용은 cpu p50 +0.007ms 수준입니다.
- gpu p50 +0.10ms는 보이는 픽셀 수 변화(§6, 차이 0.61%)와 겹치는 범위입니다.

### 3.3 worker 수

| 설정 | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|
| 자동 (12) | 2 | **0.221ms** | 0.328ms | **1.644ms** | 1.994ms |
| `--workers 1` | 2 | **0.188ms** | 0.286ms | **1.731ms** | 2.035ms |

- 오브젝트 3개에서는 worker 1개가 오히려 저렴합니다. 잡 분배·동기화 오버헤드가
  일감 자체보다 큽니다.
- 화면 해시는 기본과 완전 일치합니다(§6). 실행 전략은 픽셀을 바꾸지 않습니다.
- 큰 월드에서의 worker 이득은 [phase1-concurrency.md](phase1-concurrency.md)의
  영역이라 여기서 결론을 바꾸지 않습니다.

### 3.4 업로드 예산

| 설정 | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|
| 기본 (4MiB) | 2 | **0.221ms** | 0.328ms | **1.644ms** | 1.994ms |
| `--upload-bytes 1048576` | 2 | **0.231ms** | 0.346ms | **1.750ms** | 2.009ms |

- 이 씬의 전체 스테이징은 208B로, 예산을 1/4로 줄여도 1프레임에 다 들어갑니다.
- 화면 해시는 기본과 완전 일치합니다. 예산이 실제로 효과를 보이는 지점은
  대용량 콘텐츠이며 후속 부채로 남깁니다.

### 3.5 콘텐츠 크기

| 설정 | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 | peak GPU |
|---|---:|---:|---:|---:|---:|---:|
| 메시 3개 | 2 | **0.221ms** | 0.328ms | **1.644ms** | 1.994ms | 316B |
| 메시 1개 | 1 | **0.198ms** | 0.298ms | **1.757ms** | 2.086ms | 108B |

- draw가 하나 줄어도 gpu 시간은 같거나 오히려 미세하게 높습니다(반복 편차).
  llvmpipe에서는 쿼드 1~2개의 래스터 비용이 제출 고정비 아래입니다.
- peak 바이트는 메시 수에 비례해 줄어듭니다.

### 3.6 기존 삼각형 모드 회귀

| 설정 | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|
| `--objects 100000` | 65025 | **6.676ms** | 12.551ms | **32.748ms** | 39.638ms |

- draw 수 **65025**는 [phase1-baseline.md](phase1-baseline.md)의 `--culling on` 값과 같습니다.
- 절대 시간은 비교하지 않습니다. Phase 1 기준선은 RTX 4060/MSVC 환경이고 이 측정은
  llvmpipe/GCC 환경입니다.
- 이 환경에서는 gpu p50이 16.7ms 예산을 넘습니다. 원인은 소프트웨어
  래스터라이저의 처리 속도이며, 회귀가 아닙니다.

---

## 4. 분석

1. **투영 방식은 성능 항목이 아니다.** 2D/3D의 비용 차이는 측정 편차 아래이고,
   draw 수도 같습니다. `--view 2d`는 비교·2D 표시 경로로만 의미가 있습니다.
2. **카메라 이동 중 표시도 비용 항목이 아니다.** 행렬 재계산은 cpu에 측정 가능한
   흔적을 남기지 않습니다.
3. **작은 월드에서는 worker 자동이 손해입니다.** 단 이 결론은 오브젝트 수에
   의존하므로 기본값(자동)은 바꾸지 않습니다.
4. **업로드 예산은 콘텐츠 크기가 임계점을 넘을 때만 효과를 냅니다.** 이 씬에서는
   어떤 값을 줘도 결과가 같습니다.
5. **llvmpipe의 고정비가 작은 씬의 차이를 묻습니다.** 쿼드 개수·투영·실행 전략의
   차이가 모두 편차 아래로 사라집니다. 차이를 보려면 콘텐츠를 키워야 합니다.
6. **100k 삼각형의 예산 초과는 이 환경의 한계입니다.** draw 수가 Phase 1과 같은
   이상 기능 회귀는 없으며, 하드웨어 GPU에서의 판정은 Phase 1 기준선을 따릅니다.

---

## 5. 기본값

| 항목 | 기본값 | 근거 |
|---|---|---|
| 투영 방식 | **원근 (3D)** | 2D와 비용이 같고 원근이 제품 기본 화면이다. 2D는 비교용 |
| worker 수 | **자동 (0)** | 3개 오브젝트에서의 손해는 일시적이고 큰 월드에서 자동이 유리하다 |
| 업로드 예산 | **4MiB (`--upload-bytes 0`)** | 이 씬에서는 무차이. 큰 콘텐츠에서의 효과는 후속 측정 |
| near / far | **0.1 / 100** | 3-B4, 3-C4와 동일 |

---

## 6. 검증

캡처 프레임(359번) 해시로 화면 동일성을 판정했습니다. fixture 해시는 메시 3개
설정에서 `67c068dca69c4258`, 메시 1개에서 `6277654ee6576655`입니다.

| 설정 | frameHash | 기본과의 차이 | 판정 |
|---|---|---|---|
| base3d | `fabfefa8b3733c9e` | - | 기준. 3-D0-2/3-D1 측정값과 동일 |
| view2d | `cf9b9c060622972e` | 84436px (9.16%) | 상이 — 의도대로 투영이 다름 |
| cammove | `3087825bfd866a0a` | 5654px (0.61%) | 상이 — 의도대로 카메라가 움직임 |
| workers1 | `fabfefa8b3733c9e` | 0px | 동일 |
| upload1m | `fabfefa8b3733c9e` | 0px | 동일 |
| mesh1 | `cb481af98f4cc69e` | - (콘텐츠가 다름) | 상이 |

Debug 빌드(검증 레이어 on)에서의 캡처 정확성은 [frame-capture.md](frame-capture.md)가
인용합니다. 이 문서의 측정은 RelWithDebInfo라 검증 레이어가 꺼져 있습니다.

---

## 7. 한계와 가정

- llvmpipe 소프트웨어 래스터라이저 측정이다. 절대 시간은 하드웨어 GPU와 다르며,
  이 문서 안의 설정 간 비교로만 읽어야 한다.
- Phase 1 기준선(RTX 4060/MSVC)과는 환경이 달라 절대 시간을 비교하지 않는다.
  draw 수와 해시로 기능 회귀만 판정한다.
- `--present immediate`를 요청했지만 드라이버가 Fifo로 폴백한다. fps는 판정에 쓰지 않는다.
- 업로드 예산의 효과는 이 씬의 콘텐츠 크기(스테이징 208B)에서는 관찰할 수 없다.
  대용량 콘텐츠에서의 측정은 후속 부채다.
- worker 수 비교는 오브젝트 3개 단일 씬이다. 큰 월드에서의 결론은
  [phase1-concurrency.md](phase1-concurrency.md)를 따른다.
