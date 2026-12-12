# Phase 3 3-C4 — 3D 씬 측정

> 측정일: 2026-12-12
>
> 이 문서는 [phase3.md](../roadmap/phase3.md) 3-C4의 산출물이다. 같은 카메라·콘텐츠에서
> 배치 변환 on/off, 깊이 on/off, 프러스텀 컬링 on/off의 프레임 비용과 draw 호출 수를
> 비교하고, 3D 씬 기본값을 정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 배치 변환은 프레임 비용을 바꾸나? | on draws **2**, off draws **3** (gpu p50 1.723ms → 1.854ms) | 차이는 변환 연산이 아니라 **화면에 들어온 오브젝트 수** 때문이다. off는 배치가 무시되어 셋이 원점에 겹친다 |
| 깊이 버퍼는 프레임 비용을 바꾸나? | on gpu p50 **1.802ms**, off **1.759ms** (draws 2로 동일) | 깊이 테스트·쓰기 비용은 약 **0.04ms(2.4%)**. 대신 off는 draw 순서가 가림을 정한다 |
| 컬링은 draw 호출을 줄이나? | on **2**, off **3** | 화면 밖 3번째 오브젝트를 기록하지 않는다. 오프스크린이라 GPU 시간 차이는 없다 |
| 깊이 정밀도는 충분한가? | 6.0m **0.021mm**, 7.5m **0.033mm**, far 100m **11.9mm** | near 0.1 / far 100. 측정 씬(6.0~7.5m)에서 Z-fighting 없음 |
| 기본 설정은 프레임 예산 안인가? | cpu p50 **0.232~0.250ms**, gpu p50 **1.723~1.806ms** | 60fps 예산 16.7ms의 **1.4~1.5% / 10.3~10.8%**. 여유가 크다 |

핵심 한 줄: **"3D 씬의 기본값은 변환 on, 깊이 on, 컬링 on이다. 세 기능의 비용은 모두
16.7ms 예산의 11% 안쪽이고, 각각 올바른 배치·가림·가시 집합을 만드는 데 필요하다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux (Wayland, libdecor) |
| GPU | llvmpipe (LLVM 20.1.2, 256 bits, Cpu) — Vulkan 소프트웨어 래스터라이저 |
| 빌드 | GCC, C++20, RelWithDebInfo (`gcc-bench` 프리셋) |
| 검증 레이어 | OFF (성능 측정). 정확성은 Debug 실행 결과를 인용한다(§6) |
| 해상도 / swapchain | 1280x720 / images=4 |
| present 요청 | immediate (드라이버가 Fifo로 폴백, 60fps 상한) |
| 깊이 형식 | `D32_SFLOAT_S8_UINT`, 깊이 테스트 `LESS`, 깊이 쓰기 on |
| 워밍업 / 측정 | 60 / 300 프레임, 설정마다 3회 반복 |
| 콘텐츠 | `tests/fixtures`, `--mesh` 3개 (`uv_quad.gltf`, `uv_quad_jpeg.gltf`, `uv_quad.gltf`) |
| 카메라 | eye=(0,0,4), target=(0,0,0), up=+Y, FOV 60°, near 0.1, far 100 |

`--mesh` 3개는 이미 측정용으로 배치되어 있다 (`apps/sandbox/scene.cpp`).

- 0번: x=-0.5, z=-2.0 — 화면 왼쪽·가까이
- 1번: x=0.2, z=-3.5 — 화면 가운데·멀리, 0번과 화면에서 겹친다
- 2번: x=22 — 프러스텀 밖

> present가 Fifo로 폴백되어 **fps는 처리량 지표가 아니다.** 이 문서의 판정은
> `cpu p50/p95`, `gpu p50/p95`, `record` 구간, `draws`, 깊이 정밀도로 한다.

---

## 2. 지표와 측정 명령

지표 정의는 [phase3-b4.md](phase3-b4.md) §2와 같다. `draws`는 마지막 측정 프레임의
draw call 수이고, `gpu`는 timestamp query로 잰 GPU 프레임 시간, `record`는 렌더 패스
기록 구간이다.

```bash
cmake --preset gcc-bench
cmake --build build/gcc-bench --target sandbox -j6

BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--content tests/fixtures \
  --mesh texture/uv_quad.gltf \
  --mesh texture/uv_quad_jpeg.gltf \
  --mesh texture/uv_quad.gltf \
  --benchmark --frames 300 --warmup 60 --log-level info --present immediate"

# 배치 변환 on/off
$BIN $COMMON --transform on
$BIN $COMMON --transform off

# 깊이 on/off
$BIN $COMMON --depth on
$BIN $COMMON --depth off

# 컬링 on/off
$BIN $COMMON --culling on
$BIN $COMMON --culling off
```

설정마다 3회 반복하고, 표의 값은 3회의 중앙값이다. 각 비교에서 나머지 두 스위치는
기본값(on)으로 둔다. 즉 기본 경로는 `--transform on --depth on --culling on`이다.

`--transform off`는 `SceneObject::transform`(데모 배치 행렬)을 게시에서 무시하고 glTF
노드 변환만 쓴다. World 경계도 같은 변환으로 계산하므로 컬링과 그리기가 일치한다.
`--depth off`는 파이프라인의 깊이 테스트와 깊이 쓰기를 함께 끈다. `--culling off`는
가시 집합을 걸러내지 않고 모든 World 오브젝트를 기록한다.

---

## 3. 결과

### 3.1 배치 변환 on/off

| 설정 | draws | cpu p50 | cpu p95 | record p50 | cull p50 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `--transform on` | 2 | **0.232ms** | 0.354ms | 0.118ms | 0.110ms | **1.723ms** | 2.079ms |
| `--transform off` | 3 | **0.255ms** | 0.365ms | 0.126ms | 0.119ms | **1.854ms** | 2.148ms |

- `--transform on`에서 3번째 메시는 x=22로 프러스텀 밖이라 컬링된다(draws 2).
  `--transform off`는 배치 변환을 무시하므로 세 메시가 모두 원점에 겹치고, 3번째도
  화면 안에 들어와 draws 3이 된다.
- 그래서 off의 비용 증가(gpu +0.131ms, cpu +0.023ms)는 **변환 행렬 연산이 아니라
  추가로 보이는 draw**에서 온다. `record` +0.008ms와 `cull` +0.009ms도 오브젝트
  하나를 더 기록·판정한 값이다.
- 변환 자체의 비용은 `camera`·`record` 해상도 아래다. 변환 off는 화면 결과가
  틀리므로(겹침) 측정 기준선일 뿐 기본값이 될 수 없다.

### 3.2 깊이 on/off

| 설정 | draws | cpu p50 | cpu p95 | record p50 | cull p50 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `--depth on` | 2 | **0.250ms** | 0.376ms | 0.125ms | 0.117ms | **1.802ms** | 2.159ms |
| `--depth off` | 2 | **0.227ms** | 0.342ms | 0.116ms | 0.108ms | **1.759ms** | 2.083ms |

- 두 설정 모두 draws 2로 가시 집합이 같다. 0번(가까이)과 1번(멀리) 쿼드는 화면에서
  약 118x166px 겹친다.
- 깊이 on이면 가까운 0번이 겹침 영역에서 1번을 가린다. off면 draw 순서(0 → 1)에 따라
  나중에 그린 1번이 0번을 덮는다. 즉 off는 "가림이 틀린" 결과다.
- 비용은 on이 gpu p50 +0.043ms(2.4%)다. cpu p50 차이 0.023ms는 반복 범위가 맞닿아
  (on 0.248~0.261, off 0.223~0.246) 유의미한 차이로 보기 어렵다.
- 소프트웨어 래스터라이저에서도 깊이 테스트·쓰기 비용은 작다. 깊이 on/off의 판단은
  성능이 아니라 **가림의 정확성**으로 해야 한다.

### 3.3 프러스텀 컬링 on/off

| 설정 | draws | cpu p50 | cpu p95 | record p50 | cull p50 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|---:|---:|
| `--culling on` | 2 | **0.247ms** | 0.358ms | 0.125ms | 0.117ms | **1.806ms** | 2.094ms |
| `--culling off` | 3 | **0.250ms** | 0.367ms | 0.128ms | 0.121ms | **1.829ms** | 2.116ms |

- 컬링 on이 화면 밖 3번째 메시를 기록하지 않아 draws가 3 → 2로 줄어든다.
- 프레임 비용 차이는 작다. 오프스크린 메시는 클리핑되어 프래그먼트를 만들지 않으므로
  GPU 시간은 사실상 같고, CPU도 draw 하나의 record 비용(약 0.003ms)만 줄어든다.
- **컬링의 이득은 화면 밖 오브젝트 수에 비례한다.** 이 씬은 3개 중 1개만 밖이라
  차이가 작지만, 큰 월드에서는 기록·제출 비용을 그대로 없앤다.

### 3.4 깊이 정밀도

측정 씬의 표면 거리는 6.0m(0번)와 7.5m(1번)이다. [phase3-b4.md](phase3-b4.md) §2의
식으로 기본 near 0.1 / far 100에서 계산하면 다음과 같다.

| 거리 | float32 깊이 분해능 |
|---:|---:|
| 6.0m | 0.021mm |
| 7.5m | 0.033mm |
| far 평면(100m) | 11.9mm |

두 쿼드는 1.5m 떨어져 있고, 겹침 영역의 깊이 차이도 수 mm 이상이므로 Z-fighting이
생기지 않는다. near/far를 바꾸지 않았으므로 [phase3-b4.md](phase3-b4.md) §4.3의
정밀도 곡선이 그대로 적용된다.

### 3.5 기본 설정의 프레임 예산

| 경로 | draws | cpu p50 | gpu p50 | 16.7ms 대비 |
|---|---:|---:|---:|---|
| 기본 (transform on, depth on, culling on) | 2 | 0.232~0.250ms | 1.723~1.806ms | cpu **1.4~1.5%**, gpu **10.3~10.8%** |

기본값과 같은 설정으로 돈 세 비교(변환 on, 깊이 on, 컬링 on)의 **중앙값 범위**다.
개별 3회 반복까지 넣으면 cpu p50은 0.232~0.261ms, gpu p50은 1.715~1.833ms다.

---

## 4. 분석

1. **배치 변환은 "비용"이 아니라 "정확성" 항목이다.** 변환 on/off의 프레임 차이는
   화면에 들어온 오브젝트 수에서 온다. off는 세 메시를 원점에 겹쳐 배치 자체를
   무의미하게 만든다. 기본값 on은 필수다.
2. **깊이 버퍼는 가림을 결정하고, 비용은 작다.** on/off의 gpu 차이는 0.04ms(2.4%)다.
   off는 draw 순서가 가림을 정하므로 겹치는 쿼드에서 먼 쿼드가 앞 쿼드를 덮는다.
   기본값 on은 필수다.
3. **컬링은 draw 호출 수를 줄인다.** 이 씬에서는 3 → 2다. 오프스크린 오브젝트가
   프래그먼트를 만들지 않아 GPU 시간 차이는 작지만, 기록·제출할 draw가 줄어드는
   효과는 월드가 커질수록 커진다.
4. **세 기능 모두 기본값을 바꿀 성능 근거가 없다.** 각각 16.7ms 예산의 11% 안쪽이며,
   끄면 화면 결과가 틀려진다. 스위치는 측정·회귀 비교용으로만 쓴다.
5. **깊이 정밀도는 near/far가 결정한다.** 3-B4와 같은 기본값(0.1/100)에서 측정 씬은
   0.02~0.03mm 분해능을 갖는다. 3-C4는 이 값을 바꾸지 않는다.

---

## 5. 기본값

| 항목 | 기본값 | 근거 |
|---|---|---|
| 배치 변환 | **on** | off는 배치를 무시해 오브젝트가 원점에 겹친다. 변환 비용은 측정 한계 아래다 |
| 깊이 테스트·쓰기 | **on** (`LESS`) | off는 draw 순서가 가림을 정해 앞뒤가 틀린다. 비용은 gpu p50 2.4%다 |
| 프러스텀 컬링 | **on** | draws를 3 → 2로 줄인다. 화면 밖 오브젝트가 많을수록 이득이 커진다 |
| near / far | **0.1 / 100** | 3-B4와 동일. 측정 씬 0.021~0.033mm, far 11.9mm |

---

## 6. 검증

Debug 빌드(검증 레이어 on)에서 같은 3개 메시로 여섯 설정을 실행했다
(`--frames 30 --warmup 90`).

| 설정 | draws | VUID/ERROR |
|---|---:|---|
| `--transform on` | 2 | 0 |
| `--transform off` | 3 | 0 |
| `--depth on` | 2 | 0 |
| `--depth off` | 2 | 0 |
| `--culling on` | 2 | 0 |
| `--culling off` | 3 | 0 |

Draw 수는 RelWithDebInfo 측정과 같다. 검증 레이어가 켜진 상태에서도 오류가 없다.

---

## 7. 한계와 가정

- llvmpipe 소프트웨어 래스터라이저 측정이다. 절대 시간은 하드웨어 GPU와 다르며,
  이 문서 안의 설정 간 비교로만 읽어야 한다.
- 0번·1번 쿼드의 화면 겹침(약 118x166px)은 카메라·종횡비 1280x720에서 계산한 값이다.
  창 크기가 바뀌면 겹침 픽셀 수도 바뀐다.
- 깊이 정밀도는 3-B4와 같은 식으로 계산한 값이며, 이번 측정에서 새로 측정하지 않았다.
- draw 순서는 World 삽입 순서(0 → 1 → 2)를 따른다. `--depth off`의 가림 결과는 이
  순서에 의존한다.
- `--transform off`는 World 공간 배치에만 적용된다. `--objects`의 clip 공간 월드는
  Phase 1 회귀 경로이므로 옵션 조합을 거부한다.
