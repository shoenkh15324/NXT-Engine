# Phase 3 3-A4 — 카메라 측정

> 측정일: 2026-12-10
>
> 이 문서는 [phase3.md](../roadmap/phase3.md) 3-A4의 산출물이다. 같은 카메라·콘텐츠에서
> 카메라 on/off와 이동·회전·줌 on/off의 프레임 비용을 비교하고, 카메라 연산이 프레임
> 예산 안에 있는지 판정해 기본값을 정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 카메라 행렬 재계산은 얼마인가? | `camera` 구간 p50 **0.002ms**(2µs), p95 **0.002~0.003ms** | 60fps 예산 16.7ms의 **0.012%**. 카메라 연산은 프레임 예산을 거의 쓰지 않는다 |
| 카메라 on/off가 프레임 표본에 보이나? | cpu p50 **0.667 → 0.693ms** (+0.026ms) | 같은 설정 반복 편차(최대 0.14ms)보다 작다. 전체 프레임 표본으로는 구분되지 않는다 |
| 이동·회전·줌을 매 프레임 적용하면? | cpu p50 **0.685~0.712ms**, gpu p50 **0.092~0.093ms**, draws **3 고정** | 카메라가 매 프레임 바뀌어도 프레임 비용과 draw call 수가 그대로다 |
| 카메라를 움직이는 호출 자체는? | move **1.8µs**, rotate **3.8µs**, zoom **1.7µs** (프레임당 평균) | 3-A5에서 입력마다 호출해도 프레임 예산의 0.02% 수준이다 |
| 기본값은? | 카메라 **on**(프레임마다 재계산), 컬링 **on**, 프로파일러 **on**, 카메라 동작 **none** | 카메라 비용이 예산 대비 무시할 수준이므로 기본 경로에서 켜 둔다 |

핵심 한 줄: **"카메라 행렬 재계산은 프레임당 약 2µs, 이동·회전·줌 주입은 4µs 이하이고
draw call·cpu·gpu 프레임 비용은 바뀌지 않는다. 카메라는 3-A의 프레임 예산을 쓰지 않으므로
기본값은 카메라 on으로 고정한다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux (Wayland, libdecor) |
| GPU | Microsoft Direct3D12 (Intel Arc Graphics, IntegratedGpu), Mesa dzn |
| 빌드 | GCC, C++20, RelWithDebInfo (`gcc-bench` 프리셋) |
| 검증 레이어 | OFF (성능 측정). 정확성은 Debug 빌드 결과를 인용한다(§8) |
| 해상도 / swapchain | 1280x720 / images=4 |
| present 요청 | immediate |
| 실제 present | **Fifo로 폴백** (드라이버가 immediate 미지원). 60fps 상한 |
| 워밍업 / 측정 | 60 / 300 프레임 |
| 반복 | 설정마다 3회 |
| 콘텐츠 | 기본 데모 씬 (`tests/fixtures`, meshes=3, textures=2, draws=3) |
| 카메라 | `Camera` 기본값: eye=(0,0,4), target=(0,0,0), up=+Y, FOV 60°, near 0.1, far 100 |

> present가 Fifo로 폴백되어 **fps는 처리량 지표가 아니다.** 이 문서의 판정은
> `cpu p50/p95`, `gpu p50/p95`, `camera` 구간, `draws`로 한다.

---

## 2. 지표 정의

| 지표 | 정의 | 읽는 법 |
|---|---|---|
| `cpu p50/p95` | 프레임 시작 → submit까지의 CPU 시간 | 컬링·기록·제출 비용 |
| `gpu p50/p95` | timestamp query로 잰 GPU 프레임 시간 | 그리기 비용 |
| `camera` 구간 | 엔진 프레임 콜백의 `setAspect()` + `view()` + `projection()` + `frustum()` | 카메라 행렬 재계산 비용 |
| `cull` / `record` / `submit` 구간 | Phase 1·2와 같은 구간 | 나머지 CPU 비용 |
| `draws` | 마지막 측정 프레임의 draw call 수 | 제출 부하. 카메라가 바뀌어도 유지되어야 한다 |
| `camera motion cost` | 샌드박스가 측정 프레임마다 `move/rotate/zoom` 호출 시간을 합산한 평균 | 카메라를 움직이는 호출 자체의 비용 |

`camera` 구간은 3-A4에서 추가한 계측이다. 프로파일러를 켜면 모든 실행의 구간 목록이
`record, camera, cull, submit`으로 고정된다.

---

## 3. 측정 명령

```bash
cmake --preset gcc-bench
cmake --build build/gcc-bench --target sandbox -j6

BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--benchmark --frames 300 --warmup 60 --log-level info --present immediate"

# (a) 카메라 off: 생성 시점 행렬을 재사용
$BIN $COMMON --camera off

# (b) 카메라 on: 프레임마다 행렬 재계산 (기본값)
$BIN $COMMON --camera on

# (c)~(e) 이동·회전·줌을 측정 프레임마다 주입
$BIN $COMMON --camera on --camera-motion move
$BIN $COMMON --camera on --camera-motion rotate
$BIN $COMMON --camera on --camera-motion zoom
```

설정마다 3회 반복하고, 표의 값은 3회의 중앙값이다.

`--camera off`는 렌더 결과를 바꾸지 않는다. 엔진이 생성 시점의 `view`·`projection`·
`frustum`을 한 번만 계산해 프레임마다 재사용하므로, 같은 콘텐츠에서 **카메라 연산만**
빠진 실행이 된다. 대신 창 크기가 바뀌어도 aspect를 다시 계산하지 않는다(측정 전용).

`--camera-motion`은 측정 프레임마다 `move(+0.1, 0, 0)`, `rotate(±0.01rad, 0)`,
`zoom(±0.01rad)`를 번갈아 적용한다. 부호를 매 프레임 뒤집어 두 상태를 오가게 하므로
카메라가 씬 밖으로 누적 이동하지 않고, draw call 수가 유지된다.

---

## 4. 결과

### 4.1 카메라 on/off와 이동·회전·줌

| 설정 | cpu p50 | cpu p95 | gpu p50 | gpu p95 | record p50 | camera p50 | draws |
|---|---|---|---|---|---|---|---|
| `--camera off` | 0.667ms | 1.028ms | 0.093ms | 0.173ms | 0.208ms | — | 3 |
| `--camera on` (기본) | 0.693ms | 1.062ms | 0.092ms | 0.193ms | 0.216ms | 0.002ms | 3 |
| `--camera-motion move` | 0.712ms | 1.020ms | 0.093ms | 0.155ms | 0.220ms | 0.002ms | 3 |
| `--camera-motion rotate` | 0.708ms | 0.987ms | 0.092ms | 0.169ms | 0.215ms | 0.002ms | 3 |
| `--camera-motion zoom` | 0.685ms | 1.005ms | 0.093ms | 0.186ms | 0.212ms | 0.002ms | 3 |

같은 설정의 3회 cpu p50 범위는 `off` 0.660~0.712ms, `on` 0.643~0.717ms,
`move` 0.659~0.797ms, `rotate` 0.670~0.714ms, `zoom` 0.681~0.713ms였다.
카메라 설정 간 차이는 -0.008~+0.045ms로, 이 반복 편차(최대 0.138ms) 안에 들어간다.

### 4.2 카메라를 움직이는 호출 비용

| 동작 | 1회 평균 (3회 중앙값) | 3회 범위 |
|---|---|---|
| `move(+0.1, 0, 0)` | 1.787µs | 1.600~2.090µs |
| `rotate(±0.01rad, 0)` | 3.763µs | 3.524~3.812µs |
| `zoom(±0.01rad)` | 1.748µs | 1.556~1.915µs |

이 값은 엔진 프레임 표본 밖(제시 후 다음 프레임 기록 전)에서 호출한 시간을 합산한
평균이다. `camera` 구간(2µs)은 그 변경을 반영해 다음 프레임이 행렬을 다시 계산한
시간이다. 둘을 합쳐도 프레임당 6µs를 넘지 않는다.

---

## 5. 분석

1. **카메라 재계산은 2µs다.** `lookAt` + `perspective` + 프러스텀 평면 추출을 합쳐
   p50 0.002ms다. 16.7ms 예산의 0.012%로, 프레임 표본의 잡음보다 작다. 그래서
   on/off 비교는 `cpu p50`이 아니라 `camera` 구간으로 판정해야 한다.
2. **매 프레임 이동·회전·줌을 넣어도 프레임 비용은 그대로다.** 세 설정 모두
   `camera` 구간이 0.001~0.002ms로 같고 draws가 3으로 유지됐다. 카메라 값이 매 프레임
   바뀌는 것 자체는 추가 비용을 만들지 않는다 — 행렬 계산량은 값과 무관하다.
3. **회전이 이동·줌보다 비싸다(3.8µs vs 1.7~1.8µs).** `rotate()`는 up 축 회전,
   right 축 재계산, 고도 제한을 거치기 때문이다. 그래도 60fps 예산의 0.023%다.
4. **draw call은 카메라에 영향받지 않는다.** 컬링 프러스텀이 카메라에서 나오므로
   이동·회전 시 가시 집합이 바뀔 수 있지만, ±0.1 이동·±0.01rad 변화에서는 데모 씬의
   draws가 3으로 고정됐다. 3-A5에서 입력으로 카메라를 움직여도 제출 부하는 그대로다.

---

## 6. 기본값

| 항목 | 기본값 | 근거 |
|---|---|---|
| 카메라 행렬 갱신 | **on** (프레임마다 재계산) | 2µs. 캐시·조건부 갱신을 넣을 이유가 없다 |
| 카메라 동작 주입 | **none** | 일반 실행은 정지 카메라. `--camera-motion`은 측정 옵션이다 |
| 컬링 | **on** | Phase 1·2 기준선과 같다. 카메라 이동에도 draws가 안정적이다 |
| 프로파일러 | **on** | `camera` 구간을 포함한 프레임 구간을 기본으로 남긴다 |
| `--camera off` | 측정 전용 | 생성 시점 aspect 고정. 리사이즈 정확성이 필요한 실행에는 쓰지 않는다 |

---

## 7. 한계

- 데모 씬은 draws=3, cpu p50≈0.7ms로 작다. 카메라 비용이 프레임 표본 잡음보다 작아
  전체 프레임 지표만으로는 on/off 차이를 분리할 수 없다. 이 문서는 `camera` 구간과
  호출 평균으로 판정한다.
- 측정 호스트의 Vulkan 구현은 Mesa dzn(비conformant)이고 present는 Fifo로 폴백된다.
  fps·wall 시간은 처리량 지표로 쓰지 않았다.
- `camera motion cost`는 샌드박스가 `steady_clock`으로 잰 값이라 타이머 해상도(수십 ns)
  만큼 과대평가될 수 있다. 1µs 미만 차이는 판정에 쓰지 않았다.
- `--camera off`는 월드→뷰 변환을 끄는 것이 아니라 프레임별 재계산을 끄는 것이다.
  셰이더의 `uProjection * uView * model` 경로와 draw call 수는 켠 실행과 같다.

---

## 8. 검증

Debug 빌드(검증 레이어 ON)에서 같은 4개 설정을 10프레임씩 실행해 VUID·ERROR가 0임을
확인했다.

```bash
for args in "--camera off" "--camera on --camera-motion move" \
            "--camera on --camera-motion rotate" "--camera on --camera-motion zoom"; do
  ./build/gcc/apps/sandbox/sandbox --benchmark --frames 10 --warmup 2 --log-level info $args
done
```

- 검증 레이어 오류: **0**
- 전체 default 테스트: **419/419 통과**
- 옵션 거부 확인: `--camera-motion` without `--benchmark`, `--camera off` +
  `--camera-motion`, `--camera off` + `--camera-move`, `--transition-at` +
  `--camera-motion`, 잘못된 `--camera` 값이 모두 오류로 종료된다.
