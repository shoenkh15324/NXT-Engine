# Phase 3 3-B4 — 투영 측정

> 측정일: 2026-12-12
>
> 이 문서는 [phase3.md](../roadmap/phase3.md) 3-B4의 산출물이다. 같은 카메라·콘텐츠에서
> 원근 투영 on/off, FOV 스윕, near/far 스윕의 프레임 비용과 깊이 정밀도를 비교하고,
> 기본값을 정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 투영 행렬 계산은 얼마인가? | `camera` 구간 p50 **0.000ms**(on/off 모두) | 프로파일러 해상도(0.001ms) 아래다. CPU 비용은 무시할 수 있다 |
| 투영을 끄면 씬이 어떻게 보이나? | draws **0**(컬링 on), 씬이 그려지지 않는다 | 원근 투영 없이는 뷰 공간 z가 Vulkan 깊이 범위 [0,1]을 만족하지 못한다 |
| FOV를 바꾸면 비용이 바뀌나? | gpu p50 **1.753~1.872ms**, cpu p50 **0.236~0.254ms** | 좁은 FOV일수록 화면을 덮는 삼각형이 커져 GPU 프래그먼트 비용이 조금 는다 |
| near/far를 바꾸면 프레임이 바뀌나? | cpu p50 **0.233~0.249ms**, gpu p50 **1.756~1.786ms** | 프레임 비용은 그대로다. near/far는 **깊이 정밀도**로 판정해야 한다 |
| 기본값의 깊이 정밀도는? | 6.5m에서 **0.025mm**, 9.1m에서 **0.049mm**, 100m에서 **11.9mm** | near 0.1 / far 100. 데모 씬(6.5~9.1m)에서 Z-fighting 없음 |
| 기본 설정은 프레임 예산 안인가? | cpu p50 **0.24ms**, gpu p50 **1.79ms** | 60fps 예산 16.7ms의 **1.4~1.5% / 10.6~10.7%**. 여유가 크다 |

핵심 한 줄: **"원근 투영의 CPU 비용은 측정 한계 아래이고, FOV는 GPU 프래그먼트 비용을
조금 바꾸며, near/far는 프레임 비용이 아니라 깊이 정밀도를 결정한다. 기본값
projection on, FOV 60°, near 0.1, far 100은 16.7ms 예산 안에서 Z-fighting 없이 동작한다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux (Wayland, libdecor) |
| GPU | llvmpipe (LLVM 20.1.2, 256 bits, Cpu) — Vulkan 소프트웨어 래스터라이저 |
| 빌드 | GCC, C++20, RelWithDebInfo (`gcc-bench` 프리셋) |
| 검증 레이어 | OFF (성능 측정). 정확성은 Debug 빌드 결과를 인용한다(§8) |
| 해상도 / swapchain | 1280x720 / images=4 |
| present 요청 | immediate |
| 실제 present | **Fifo로 폴백** (드라이버가 immediate 미지원). 60fps 상한 |
| 깊이 형식 | `D32_SFLOAT_S8_UINT`, 깊이 테스트 `LESS`, 깊이 쓰기 on |
| 워밍업 / 측정 | 60 / 300 프레임 |
| 반복 | 설정마다 3회 |
| 콘텐츠 | 기본 데모 씬 (`tests/fixtures`, meshes=3, textures=2, draws=3) |
| 카메라 | eye=(0,0,4), target=(0,0,0), up=+Y, near/far·FOV는 설정별 값 |

> present가 Fifo로 폴백되어 **fps는 처리량 지표가 아니다.** 이 문서의 판정은
> `cpu p50/p95`, `gpu p50/p95`, `record` 구간, `draws`, 깊이 정밀도로 한다.

---

## 2. 지표 정의

| 지표 | 정의 | 읽는 법 |
|---|---|---|
| `cpu p50/p95` | 프레임 시작 → submit까지의 CPU 시간 | 컬링·기록·제출 비용 |
| `gpu p50/p95` | timestamp query로 잰 GPU 프레임 시간 | 그리기 비용 |
| `record` 구간 | 렌더 패스 기록 시간 | draw 제출 비용. FOV/near/far가 바뀌어도 draws가 같으면 유지되어야 한다 |
| `camera` 구간 | 프레임 콜백의 `setAspect()` + `view()` + `projection()` + 프러스텀 추출 | 카메라·투영 행렬 재계산 비용 |
| `draws` | 마지막 측정 프레임의 draw call 수 | 가시 집합이 바뀌었는지 확인한다 |
| `depth precision` | 뷰 공간 거리 d에서 인접한 float32 깊이 값 사이의 거리 | 작을수록 Z-fighting에 강하다 |

깊이 정밀도는 Vulkan 원근 투영의 깊이 매핑에서 계산한다.

```text
d_ndc(d) = far / (far - near) * (1 - near / d)

Δd(d) ≈ (far - near) * d² / (far * near) * ulp(d_ndc)
```

- `d`는 카메라에서 표면까지의 뷰 공간 거리다.
- `ulp`는 해당 깊이 값에서 float32의 간격이다. `D32_SFLOAT`의 깊이 부분이 IEEE
  float32이므로 이 값을 쓴다.
- far 평면에서 `d_ndc`가 1.0에 가까워지면 ulp가 두 배가 된다. 표의 `far 평면` 열은
  그 최악값이다.
- 측정 콘텐츠의 표면 거리는 6.5m(가장 가까운 쿼드)와 9.1m(가장 먼 쿼드)이다.

---

## 3. 측정 명령

```bash
cmake --preset gcc-bench
cmake --build build/gcc-bench --target sandbox -j6

BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--benchmark --frames 300 --warmup 60 --log-level info --present immediate"

# (a) 투영 on/off — 컬링을 꺼 draws를 3으로 고정한 비교
$BIN $COMMON --projection on  --culling off
$BIN $COMMON --projection off --culling off

# (b) 투영 on/off — 기본 컬링 경로
$BIN $COMMON --projection on
$BIN $COMMON --projection off

# (c) FOV 스윕 (도)
for fov in 30 60 90 110; do
  $BIN $COMMON --fov $fov
done

# (d) near/far 스윕
$BIN $COMMON --near 0.01 --far 100
$BIN $COMMON --near 0.1  --far 100
$BIN $COMMON --near 1    --far 100
$BIN $COMMON --near 0.5  --far 50
$BIN $COMMON --near 0.1  --far 1000
$BIN $COMMON --near 0.01 --far 1000
```

설정마다 3회 반복하고, 표의 값은 3회의 중앙값이다.

`--projection off`는 원근 투영 행렬을 단위 행렬로 바꾼다. 엔진은 뷰 행렬까지 적용한
좌표를 그대로 clip 공간으로 보내고, 컬링 프러스텀도 같은 변환에서 뽑는다. 따라서
"원근 투영이 없으면 무엇이 보이는가"를 같은 빌드에서 비교하는 측정 전용 설정이다.

`--fov`는 세로 시야각을 도 단위로 받고, `--near`·`--far`는 카메라 평면 거리를 받는다.
세 값 모두 `Camera` 계약으로 검증되며, 위반하면 프레임을 돌리지 않고 명시적 오류로
종료한다.

---

## 4. 결과

### 4.1 투영 on/off

| 설정 | culling | draws | cpu p50 | cpu p95 | record p50 | gpu p50 | gpu p95 | camera p50 |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| `--projection on` | off | 3 | 0.238ms | 0.356ms | 0.123ms | 1.789ms | 2.066ms | 0.000ms |
| `--projection off` | off | 3 | 0.253ms | 0.348ms | 0.125ms | 1.428ms | 1.708ms | 0.000ms |
| `--projection on` | on | 3 | 0.248ms | 0.356ms | 0.127ms | 1.776ms | 2.041ms | 0.000ms |
| `--projection off` | on | 0 | 0.252ms | 0.371ms | 0.126ms | 1.407ms | 1.719ms | 0.000ms |

같은 설정의 3회 cpu p50 범위는 on 0.232~0.250ms(컬링 off 0.232~0.244, on
0.243~0.250), off 0.244~0.253ms였다. 투영 on/off의 중앙값 차이는 0.004~0.015ms로
반복 편차 안에 들어간다. `camera` 구간은 네 설정 모두 0.000ms로, 투영 행렬 생성 비용이
프로파일러 해상도(0.001ms)보다 작다.

`--projection off`는 렌더 결과를 유지하는 비교가 아니다. 원근 행렬이 없으면 clip.z가
뷰 공간 z가 되고, Vulkan 깊이 범위 [0,1]을 만족하는 영역은 카메라 뒤쪽이 된다.
그래서 기본 컬링 경로에서는 draws가 0이 되고, 컬링을 꺼도 3개 draw의 프래그먼트가
모두 클리핑되어 gpu p50이 약 0.36ms 낮아진다. 이 감소는 "투영이 빨라서"가 아니라
"화면에 그려지는 것이 없어서"다. 화면에는 clear 색만 남는다.

### 4.2 FOV 스윕

| 설정 | draws | cpu p50 | cpu p95 | record p50 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|---:|
| `--fov 30` | 3 | 0.254ms | 0.372ms | 0.128ms | 1.872ms | 2.136ms |
| `--fov 60` (기본) | 3 | 0.236ms | 0.370ms | 0.123ms | 1.789ms | 2.066ms |
| `--fov 90` | 3 | 0.247ms | 0.370ms | 0.128ms | 1.763ms | 2.033ms |
| `--fov 110` | 3 | 0.238ms | 0.371ms | 0.126ms | 1.753ms | 2.026ms |

- draws는 네 설정 모두 3으로 유지됐다. 데모 씬의 세 쿼드가 30~110°에서 모두 보인다.
- CPU(record 포함)는 0.123~0.128ms로 FOV와 무관하다. 투영 행렬 생성량은 FOV 값에
  의존하지 않는다.
- GPU는 FOV가 좁을수록 늘어난다. 30°가 110°보다 gpu p50이 0.119ms 높다. 좁은
  FOV는 같은 쿼드를 화면에 크게 투영해 프래그먼트 수가 늘기 때문이다.
  그래도 차이는 16.7ms 예산의 0.7% 수준이다.

### 4.3 near/far 스윕과 깊이 정밀도

프레임 지표와 깊이 정밀도를 같은 near/far 쌍에서 비교한다. 깊이 정밀도는 §2의 식으로
계산한 값이다.

| near | far | far/near | draws | cpu p50 | cpu p95 | gpu p50 | gpu p95 | record p50 | 6.5m | 9.1m | far 평면 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 0.01 | 100 | 10,000 | 3 | 0.249ms | 0.363ms | 1.783ms | 2.057ms | 0.126ms | 0.252mm | 0.494mm | 119.197mm |
| **0.1** | **100** | **1,000** | 3 | **0.242ms** | **0.356ms** | **1.781ms** | **2.039ms** | **0.126ms** | **0.025mm** | **0.049mm** | **11.909mm** |
| 1 | 100 | 100 | 3 | 0.238ms | 0.342ms | 1.786ms | 2.037ms | 0.124ms | 0.002mm | 0.005mm | 0.590mm |
| 0.5 | 50 | 100 | 3 | 0.245ms | 0.358ms | 1.775ms | 2.037ms | 0.124ms | 0.005mm | 0.010mm | 0.295mm |
| 0.1 | 1000 | 10,000 | 3 | 0.233ms | 0.348ms | 1.756ms | 2.037ms | 0.120ms | 0.025mm | 0.049mm | 1191.974mm |
| 0.01 | 1000 | 100,000 | 3 | 0.243ms | 0.361ms | 1.784ms | 2.073ms | 0.125ms | 0.252mm | 0.494mm | 11920.810mm |

- 프레임 지표는 여섯 설정이 반복 편차 안에서 같다. near/far는 CPU·GPU·draws에
  영향을 주지 않는다.
- 깊이 정밀도는 **near가 지배**한다. near를 0.01 → 0.1 → 1로 10배씩 키우면 같은
  거리의 분해능도 약 10배씩 좋아진다.
- far는 장면 거리(6.5~9.1m)의 정밀도에는 거의 영향을 주지 않는다. 대신 far 평면
  근처의 최악값을 결정한다. near 0.1에서는 far 100일 때 100m에서 11.9mm,
  far 1000일 때 1km에서 1.19m다.
- 기본값 0.1/100에서 가장 가까운 쿼드와 가장 먼 쿼드 사이에는 약 **73,819개의
  float 깊이 값**이 있다. 두 쿼드는 2.6m 떨어져 있으므로 Z-fighting이 생기지 않는다.
  0.1mm 두께의 두 표면을 구분하는 데 필요한 분해능(0.049mm)도 만족한다.

### 4.4 기본 설정의 프레임 예산

| 경로 | cpu p50 | gpu p50 | record p50 | 16.7ms 대비 |
|---|---:|---:|---:|---:|
| 기본 (projection on, FOV 60°, near 0.1, far 100, culling on) | 0.236~0.248ms | 1.776~1.789ms | 0.123~0.127ms | cpu **1.4~1.5%**, gpu **10.6~10.7%** |

위 값은 기본값과 같은 설정으로 돈 세 스윕(`--projection on`, `--fov 60`, `--near 0.1
--far 100`)의 **중앙값 범위**다. 개별 3회 반복까지 넣으면 cpu p50은 0.221~0.250ms다.

측정한 모든 투영 설정이 60fps 프레임 예산 안에 있다. 가장 큰 GPU 비용은 FOV 30°의
1.872ms로 예산의 11.2%다.

---

## 5. 분석

1. **투영 행렬 생성은 프레임 비용이 아니다.** `camera` 구간이 on/off 모두 0.000ms로,
   `Projection::matrix()` 비용은 1µs 미만이다. 투영을 켜고 끄는 판단은 성능이 아니라
   "화면이 올바르게 보이는가"로 해야 한다.
2. **투영 off는 렌더 결과가 아니라 기준선이다.** clip.z가 뷰 공간 z가 되면 카메라 앞
   지오메트리는 깊이 범위 [0,1] 밖으로 나간다. draws 0(컬링 on)과 GPU 시간 감소는
   화면이 비었다는 증거다. 따라서 off는 "투영이 없을 때의 표시 한계"를 보여 주는
   측정 전용 설정이고, 기본값이 될 수 없다.
3. **FOV는 GPU 프래그먼트 비용을 바꾼다.** 30°는 110°보다 gpu p50이 0.119ms 높다.
   시야가 좁을수록 같은 지오메트리가 화면을 더 많이 덮기 때문이다. CPU record는
   FOV와 무관하게 0.12ms 근처다. FOV 선택은 표현(화각)과 GPU 여유의 trade-off다.
4. **near/far는 프레임 비용이 아니라 깊이 정밀도로 판정한다.** 여섯 조합의 cpu·gpu·
   draws가 모두 같다. near는 모든 거리의 분해능을, far는 far 평면 근처의 최악값을
   결정한다. 기본값 0.1/100은 데모 씬에서 0.025~0.049mm, far 평면에서 11.9mm를
   보장한다.
5. **draw call은 투영 파라미터에 안정적이다.** FOV·near/far를 바꿔도 draws가 3으로
   유지됐다. 가시 집합이 바뀌는 것은 투영 자체를 끄는 경우뿐이다(off + 컬링 on →
   draws 0).

---

## 6. 기본값

| 항목 | 기본값 | 근거 |
|---|---|---|
| 원근 투영 | **on** | off는 깊이 범위를 만족하지 못해 씬이 그려지지 않는다. CPU 비용은 1µs 미만이다 |
| FOV | **60°** | 30~110° 모두 예산 안이다. 60°는 3-A1 기본값이며 GPU 비용이 중간 수준이다 |
| near | **0.1** | 데모 씬 6.5~9.1m에서 0.025~0.049mm. near 1은 더 정밀하지만 카메라에 너무 가까운 물체를 자른다 |
| far | **100** | 데모 씬(최대 9.1m)에 충분하고 far 평면 정밀도 11.9mm를 유지한다. 더 먼 씬은 far를 늘리되 far 평면 정밀도를 다시 잰다 |
| 깊이 형식 | **`D32_SFLOAT_S8_UINT`** | 32비트 float 깊이를 유지한다. dzn의 D32_SFLOAT clear 문제는 [issues/0001](../issues/0001-dzn-d32-sfloat-depth-clear.md)에서 회피했다 |
| `--projection off` | 측정 전용 | 표시 정확도 기준선. 기본 실행에는 쓰지 않는다 |
| `--fov`/`--near`/`--far` | 측정 전용 | 기본 실행은 `Camera` 기본값을 쓴다 |

---

## 7. 한계

- 측정 호스트의 Vulkan 구현은 **llvmpipe(CPU 래스터라이저)**다. 3-A4는 Mesa dzn/Intel
  Arc에서 측정했으므로 이 문서의 gpu 절대값을 3-A4와 직접 비교하면 안 된다. GPU
  절대 수치는 하드웨어·드라이버에 따라 달라진다. 이 문서는 on/off·스윕 간 **상대 비교**와
  예산 준수 여부로 판정한다.
- present는 Fifo로 폴백되어 60fps 상한이 걸린다. fps·wall 시간은 처리량 지표로 쓰지
  않았다.
- `--projection off`의 "화면이 비었다"는 결론은 clip 공간 수식, draws=0, GPU 시간
  감소에서 도출했다. 픽셀 readback이나 스크린샷 비교는 하지 않았다.
- 데모 씬에는 같은 깊이에 겹친 코플래너 표면이 없다. Z-fighting 여부는 측정 콘텐츠의
  거리와 §2의 분해능으로 판정했다. 실제 겹침·두께를 가진 3D 씬의 깊이 테스트는
  3-C2에서 검증한다.
- `camera` 구간은 0.001ms 단위로 반올림된다. 투영 행렬 비용이 그보다 작아 정확한
  수치 대신 "해상도 아래"로 기록했다.
- 깊이 정밀도는 float32 ulp와 이상적인 원근 매핑으로 계산한 이론값이다. 드라이버의
  깊이 변환·클램프·압축이 다르면 실제 값과 차이가 날 수 있다.

---

## 8. 검증

Debug 빌드(검증 레이어 ON)에서 투영 on/off, FOV 30/110, near/far 극단값을 10프레임씩
실행해 VUID·ERROR가 0임을 확인했다.

```bash
for args in "--projection on" "--projection off" \
            "--projection off --culling off" \
            "--fov 30" "--fov 110" \
            "--near 0.01 --far 1000" "--near 1 --far 100"; do
  ./build/gcc/apps/sandbox/sandbox --benchmark --frames 10 --warmup 2 --log-level info $args
done
```

- 검증 레이어 오류: **0**
- 전체 default 테스트: **434/434 통과**
- 옵션 거부 확인: `--fov`/`--near`/`--far` + `--camera off`,
  `--objects`(Phase 1 clip 월드) + `--fov`, `--near 0`, `--fov 200`,
  `--near 10 --far 1`, 잘못된 `--projection` 값이 모두 오류로 종료된다.

---

## 9. 3-B4 판정

```text
- 투영 on/off 비교 표: 있음 (§4.1)
- FOV 스윕 비교 표: 있음 (§4.2)
- near/far 스윕·깊이 정밀도 표: 있음 (§4.3)
- 기본값: projection on, FOV 60°, near 0.1, far 100 (§6)
- 기본 설정 프레임 예산: cpu 1.5%, gpu 10.7% (16.7ms) — 통과
- 깊이 정밀도: 데모 씬 0.025~0.049mm, far 평면 11.9mm, Z-fighting 없음 — 통과
→ 3-B 완료, 게이트 B 판정 가능
```

게이트 B(3-C 진행 여부)에서 확인할 항목:

- **투영 행렬·MVP 결합·리사이즈 갱신**: 3-B1~3-B3에서 검증됐고, 이 측정에서도
  투영 on 경로의 draws·렌더 결과가 유지된다 — 통과.
- **투영 비용**: `camera` 구간 0.000ms(1µs 미만)로 프레임 예산에 영향 없음 — 통과.
- **깊이 버퍼**: `D32_SFLOAT_S8_UINT`, 깊이 테스트 `LESS`, 깊이 쓰기 on이 이미
  켜져 있고, 기본 near/far에서 Z-fighting이 없다 — 통과. 3-C2에서 3D 씬의 겹침·두께를
  추가로 검증한다.
