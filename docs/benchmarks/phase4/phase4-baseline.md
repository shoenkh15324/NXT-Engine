# Phase 4 기준선 (4-D4) — 그리기 호출 절감과 Phase 5 인계

> 측정일: 2026-12-21  이 문서는 [phase4.md](../../roadmap/phase4.md) 4-D4의 산출물이다.
> 10만 오브젝트에서 per-object와 instanced 경로를 같은 조건으로 비교하고, 조명·그림자·재질 토글 비용과
> Phase 5 후보의 우선순위를 측정 근거와 함께 고정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 10만 오브젝트에서 instancing이 씬 draw를 줄이나? | `draws` **98,910 → 1**, `batches` 0 → 1 (그림자 off) | 한 배치를 instanced draw 하나로 그린다 |
| `cpu record`와 `gpu frame`이 줄어드나? | `cpu record` **12.643 → 7.082ms**, `gpu frame` **14.378 → 8.632ms** | CPU 제출과 GPU 처리 모두 줄었지만 `batch` 계산 4.148ms가 새 비용으로 남는다 |
| `cpu submit`이 병목인가? | **0.037~0.042ms** (전 조합) | submit 호출 자체보다 draw를 기록하는 `cpu record`가 병목이다 |
| 그림자 비용은? | shadow on에서 `shadow gpu` p50 **10.9~12.5ms**, instanced `cpu record` 7.082 → 18.073ms | 그림자 패스는 10만 draw를 per-object로 기록해 shadow pass가 이제 주요 병목이다 |
| 조명 on/off 차이는? | instanced·그림자 off에서 `record` 7.082 vs 7.377ms, `gpu` 8.632 vs 9.326ms | 단일 단색 재질 fixture에서는 조명 비용 차이가 반복 편차 범위 안이다 |
| 재질 1개/8개 차이는? | `material binds` **1 → 8**, `descriptor updates` 18 → 21, peak GPU 5.95 → 21.95MiB | 재질 바인딩은 늘지만 8개에서는 `record` 약 1.1ms로 프레임을 지배하지 않는다 |
| 기존 10만 삼각형 모드 회귀는? | per-object `draws=65,025`, cpu 10.599ms / gpu 10.227ms | 같은 빌드에서 역사적 draw 수와 같은 per-object 기준선을 확보했다 |
| 게이트 D 판정 | **통과 — Phase 5로 진행** | 다음 우선순위는 shadow pass를 포함한 indirect/GPU driven이다 |

핵심 한 줄: **"instancing은 본 패스의 draw를 98,910개에서 1개로 줄였지만, 그림자 패스는 아직 10만 draw를 그대로 기록하므로 Phase 5의 최우선 병목은 shadow pass와 draw 기록 비용이다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 (WSLg, Wayland/libdecor) |
| CPU | Intel(R) Core(TM) Ultra 7 155H |
| GPU | Microsoft Direct3D12 (Intel(R) Arc(TM) Graphics) — WSLg dzn Vulkan (비conformant 경고 있음) |
| 빌드 | Clang 18.1.3, C++20, RelWithDebInfo (`build/bench-clang`, `NXT_BUILD_TESTS=OFF`, `-O2 -g -DNDEBUG`) |
| 검증 레이어 | OFF (성능 측정). 정확성은 4-D3 Debug 검증 레이어 결과를 인용한다 |
| 해상도 / swapchain | 1280x720 / images=4, `B8G8R8A8Srgb` |
| present | `immediate` 요청, 드라이버가 `Fifo`로 폴백 (60fps 상한) |
| 깊이 형식 | `D32_SFLOAT_S8_UINT`, 깊이 테스트 `LESS`, 깊이 쓰기 on |
| 프레임 | 10만 장면 30 warmup / 60 frames, 3회 중앙값 |
| 프레임(보조) | 기본 데모 재질 60 warmup / 300 frames, 3회 중앙값. `objects 100000` 30/60, 3회 중앙값 |
| 카메라 | eye=(0,2,4), target=(0,0,0), up=+Y, FOV 60°, near 0.1, far 100 |
| 콘텐츠 해시 | `instances` `ad9e7c3def0f5589`, `demo` `4fd76c7f84e1eb0b`, `objects` `14650fb0739d0383` |
| 공통 기능 | multipass on, skybox on, grid on, env dark, gridScale 1, culling on, profiler on, workers 22 |

- 10만 오브젝트 fixture는 422×237 그리드의 같은 큐브 메시 인스턴스 100,000개다.
  컬링 후 visible 수는 98,910개이며, shadow on이면 그림자 패스가 100,000 draw를 기록한다.
- 모든 측정은 `--present immediate --log-level error`로 실행했고, 결과는 `--report-json`으로 수집했다.
  호스트의 dzn은 immediate를 지원하지 않아 실제 제시는 Fifo로 폴백된다.
- 10만 장면은 프레임 비용이 커서 30/60 프레임으로 3회 반복했다.
  주요 10만 조합의 3회 `cpu p50` 편차는 1.3~6.2%, `gpu p50` 편차는 0.4~8.2%였다.

---

## 2. 지표 정의

| 지표 | 정의 | 읽는 법 |
|---|---|---|
| `draws` | 마지막 측정 프레임의 씬 패스 draw call 수 | 그림자 패스 draw는 별도이며 장면 fixture에서 shadow on이면 100,000이다 |
| `batches` | `BatchList` 배치 수 | instancing on에서 `draws == batches`여야 한다 |
| `instances / draw` | 배치당 인스턴스 수의 중앙값 | JSON은 `{:.2}` 형식이라 `9.9e+04`로 반올림된다. 실제 visible 수는 98,910이다 |
| `cpu p50/p95` | 프레임 전체 CPU 시간 p50/p95 | fence 대기를 뺀 기록·제출 비용 |
| `cpu record` | profiler `record` 구간 p50/p95 | 씬·그림자 패스의 명령 기록 비용 |
| `cpu submit` | profiler `submit` 구간 p50/p95 | 큐 제출 호출 비용 |
| `gpu frame` | timestamp 프레임 시작→끝 p50/p95 | 전체 GPU 프레임 시간 |
| `shadow gpu` | 그림자 패스 timestamp p50/p95 | shadow off면 `n/a` |
| `cpu batch` | visible 목록에서 배치 목록을 만드는 p50 | instancing에서만 발생한다 |
| `memory` | instance buffer·shadow map·transient·mesh/texture 바이트 | 아래 §4.4 참고 |

---

## 3. 측정 명령

```bash
cmake -S . -B build/bench-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNXT_BUILD_TESTS=OFF \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_STANDARD=20 -DCMAKE_CXX_STANDARD_REQUIRED=ON
cmake --build build/bench-clang --target sandbox -j22

BIN=build/bench-clang/apps/sandbox/sandbox
COMMON="--benchmark --present immediate --log-level error --multipass on --skybox on --grid on --culling on --profiler on --warmup 30 --frames 60"

# 10만 오브젝트 × instancing × lighting × shadow (8조합 × 3회)
for inst in off on; do
  for lighting in on off; do
    for shadow in off on; do
      for run in 1 2 3; do
        $BIN $COMMON --scene instances --instances 100000 \
          --instancing $inst --lighting $lighting --shadow $shadow \
          --report-json "inst_${inst}_light_${lighting}_shadow_${shadow}_run${run}.json"
      done
    done
  done
done

# 재질 1/8 × 조명 on/off (기본 데모, 4조합 × 3회)
DEMO_COMMON="--scene demo --benchmark --present immediate --log-level error --multipass on --skybox on --grid on --culling on --profiler on --warmup 60 --frames 300 --shadow off --instancing on"
for m in 1 8; do
  for lighting in on off; do
    for run in 1 2 3; do
      $BIN $DEMO_COMMON --materials $m --lighting $lighting \
        --report-json "demo_m${m}_light_${lighting}_run${run}.json"
    done
  done
done

# 기존 10만 삼각형 회귀 (instancing off/on × 3회)
OBJ_COMMON="--scene objects --objects 100000 --benchmark --present immediate --log-level error --multipass on --skybox on --grid on --culling on --profiler on --warmup 30 --frames 60 --shadow off"
for inst in off on; do
  for run in 1 2 3; do
    $BIN $OBJ_COMMON --instancing $inst --report-json "objects100k_inst_${inst}_run${run}.json"
  done
done
```

---

## 4. 결과

### 4.1 10만 오브젝트: instancing × lighting × shadow

모든 값은 3회 실행 중앙값이다. 표의 `p50/p95`는 3회의 p50·p95 중앙값이다.

| instancing | lighting | shadow | draws | batches | inst/draw | cpu p50/p95 | record p50/p95 | submit p50/p95 | gpu p50/p95 | shadow gpu p50/p95 |
|---|---|---|---|---:|---:|---:|---:|---:|---:|---:|
| on | on | off | 1 | 1 | 98,910 | 7.965/9.716ms | 7.082/8.774ms | 0.037/0.056ms | 8.632/11.528ms | n/a |
| on | on | on | 1 | 1 | 98,910 | 19.348/22.462ms | 18.073/21.076ms | 0.038/0.052ms | 18.203/21.661ms | 11.099/14.469ms |
| on | off | off | 1 | 1 | 98,910 | 8.265/10.114ms | 7.377/8.911ms | 0.039/0.057ms | 9.326/12.460ms | n/a |
| on | off | on | 1 | 1 | 98,910 | 19.445/24.005ms | 18.205/22.684ms | 0.039/0.054ms | 21.208/26.175ms | 12.539/15.347ms |
| off | on | off | 98,910 | 0 | 0 | 13.843/16.463ms | 12.643/15.300ms | 0.040/0.059ms | 14.378/17.495ms | n/a |
| off | on | on | 98,910 | 0 | 0 | 25.162/29.184ms | 23.506/27.762ms | 0.042/0.050ms | 24.800/28.198ms | 10.924/14.387ms |
| off | off | off | 98,910 | 0 | 0 | 14.338/17.767ms | 13.094/16.041ms | 0.038/0.058ms | 14.423/17.322ms | n/a |
| off | off | on | 98,910 | 0 | 0 | 25.142/27.995ms | 23.617/26.246ms | 0.041/0.052ms | 25.028/28.126ms | 10.919/14.523ms |

- instanced 경로는 모든 조합에서 `draws=1`, `batches=1`, `pipelineCreates=0`이다.
  per-object 경로는 `draws=98,910`이다. 두 경로 모두 컬링 후 같은 visible 집합을 그린다.
- instanced 경로는 shadow on에서도 본 패스 draw는 1개지만, 그림자 패스는 장면 전체 캐스터 100,000개를
  per-object draw로 기록한다. 그래서 shadow on의 `record`는 shadow off보다 약 10.5~11.0ms 크다.
- instancing으로 줄어드는 비용은 `record` 12.643→7.082ms(-5.561ms, -44.0%), `gpu frame` 14.378→8.632ms(-5.746ms, -40.0%)이다.
  반면 `cpu batch` 4.148ms, `cull` 1.36ms, 인스턴스 업로드 7.55MiB/프레임이 새 비용으로 남는다.
- `cpu submit`은 전 조합에서 0.037~0.042ms로 거의 변하지 않는다.
  현재 병목은 submit 호출 자체가 아니라 draw 기록(`record`)과 shadow pass draw 수이다.
- lighting on/off는 이 단색 큐브 fixture에서 `record`와 `gpu` 모두 반복 편차 범위 안이다.
  조명 on/off의 시각·비용 분리는 재질·텍스처가 있는 4-B4 기본 데모와 4.3 표에서 본다.

### 4.2 instancing 이득과 shadow 패스 한계

| 비교 (lighting on) | per-object | instanced | 차이 |
|---|---:|---:|---:|
| shadow off: draws | 98,910 | 1 | -98,909 |
| shadow off: record p50 | 12.643ms | 7.082ms | -5.561ms (-44.0%) |
| shadow off: gpu p50 | 14.378ms | 8.632ms | -5.746ms (-40.0%) |
| shadow on: draws | 98,910 | 1 | -98,909 |
| shadow on: record p50 | 23.506ms | 18.073ms | -5.433ms (-23.1%) |
| shadow on: gpu p50 | 24.800ms | 18.203ms | -6.597ms (-26.6%) |
| shadow on: shadow gpu p50 | 10.924ms | 11.099ms | 거의 같음 |
| shadow on과 off의 instanced record 차이 | - | 18.073 vs 7.082ms | +10.991ms |

- 본 패스에서 instancing은 draw 호출을 98,909개 줄였지만, shadow on에서는 shadow pass가 여전히 100,000 draw를 기록한다.
  shadow on의 `record` 대부분이 그림자 패스의 draw 기록이고, GPU도 `shadow gpu`가 11ms 안팎을 차지한다.
- 따라서 다음 최적화는 본 패스의 추가 batching이 아니라 **shadow pass를 포함한 draw 기록·제출 경로**를 줄이는 것이다.
  Phase 5-B의 indirect/GPU driven 후보를 최우선으로 둔다.

### 4.3 재질과 조명: 기본 데모 1/8 재질 × 조명 on/off

`--shadow off --instancing on` 기본 데모, 8개 오브젝트, 60/300 프레임, 3회 중앙값이다.
`--materials` 경로에서는 바닥면을 추가하지 않고 8개 오브젝트만 배치한다.

| 재질 수 | 조명 | draws | batches | material binds | descriptor updates | pipelines | pipeline creates | cpu p50/p95 | record p50/p95 | submit p50/p95 | gpu p50/p95 | peak GPU |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | on | 8 | 8 | 1 | 18 | 8 | 0 | 2.139/2.865ms | 1.170/1.669ms | 0.034/0.058ms | 2.255/4.254ms | 5.95 MiB |
| 1 | off | 8 | 8 | 1 | 18 | 8 | 0 | 2.015/2.708ms | 1.112/1.515ms | 0.032/0.056ms | 2.236/3.371ms | 5.95 MiB |
| 8 | on | 8 | 8 | 8 | 21 | 8 | 0 | 1.955/2.797ms | 1.094/1.582ms | 0.034/0.063ms | 2.282/4.674ms | 21.95 MiB |
| 8 | off | 8 | 8 | 8 | 21 | 8 | 0 | 1.970/2.820ms | 1.100/1.621ms | 0.034/0.061ms | 2.273/4.825ms | 21.95 MiB |

- 재질 1→8에서 `material binds`는 1→8, `descriptor updates`는 18→21, peak GPU는 5.95→21.95MiB로 늘었다.
  그러나 `record`는 약 1.1ms, `gpu`는 약 2.24~2.28ms로 재질 8개에서도 프레임을 지배하지 않는다.
- 재질 수가 늘어도 씬 파이프라인은 8개(형식 2 × 종류 4)로 고정이고 `pipelineCreates=0`이다.
  재질 스칼라가 push constant로 전달되기 때문이다.
- 이 표는 8개 재질 규모의 비교다. 수십~수백 재질에서 descriptor binds가 병목이 되는지는 5-A의 64 재질 fixture에서 다시 측정한다.

### 4.4 메모리 요약

| 설정 | draw | instance buffers | instance buffer bytes | upload bytes/frame | shadow map | transient | peak GPU (mesh+texture) |
|---|---:|---:|---:|---:|---:|---:|---:|
| instances 100k, instanced, shadow off | 1 | 16 | 41,958,400 B (40.0 MiB) | 7,912,800 B (7.55 MiB) | 0 B | 3,686,400 B (3.52 MiB) | 916 B |
| instances 100k, instanced, shadow on | 1 | 16 | 41,958,400 B (40.0 MiB) | 7,912,800 B (7.55 MiB) | 33,554,432 B (32.0 MiB) | 3,686,400 B (3.52 MiB) | 916 B |
| instances 100k, per-object, shadow off | 98,910 | 0 | 0 B | 0 B | 0 B | 3,686,400 B (3.52 MiB) | 916 B |
| objects 100k, per-object | 65,025 | 0 | 0 B | 0 B | 0 B | 3,686,400 B (3.52 MiB) | 4 B |
| objects 100k, instanced | 1 | 16 | 20,986,880 B (20.0 MiB) | 5,202,000 B (4.96 MiB) | 0 B | 3,686,400 B (3.52 MiB) | 4 B |

- instance buffer는 16개 프레임 슬롯을 미리 잡고, 실제 사용한 slot 0..3만 capacity 131,072로 성장한다.
  100k instances에서 `instanceBuffers=16`, `instanceAllocations=20`이며 워밍업 뒤 추가 할당은 없다.
- `peak GPU`는 엔진의 mesh·texture 레지스트리 기준이다. instance buffer·shadow map·transient는 위 표처럼 별도로 집계한다.
- shadow on은 2048 해상도 기준 32MiB를 추가하고, transient는 offscreen 1280x720 경로에서 3.52MiB다.

### 4.5 기존 10만 삼각형 모드 회귀

같은 `build/bench-clang` 실행 파일에서 `--scene objects --objects 100000 --shadow off`로 측정했다.
3회 중앙값이며 fixture hash는 `14650fb0739d0383`이다.

| instancing | draws | batches | inst/draw | cpu p50/p95 | record p50/p95 | submit p50/p95 | gpu p50/p95 |
|---|---|---:|---:|---:|---:|---:|---:|
| off (역사적 per-object 경로) | 65,025 | 0 | 0 | 10.599/11.893ms | 9.467/10.623ms | 0.039/0.060ms | 10.227/14.168ms |
| on | 1 | 1 | 65,025 | 7.397/9.803ms | 6.272/8.346ms | 0.042/0.067ms | 3.126/5.978ms |

- per-object 경로의 `draws=65,025`가 Phase 1·3의 10만 삼각형 모드 기준선과 일치한다.
- 같은 빌드에서 `--instancing on`은 clip 공간 오브젝트도 하나의 배치로 묶어 draw를 1개로 줄인다.
  회귀 기준은 per-object 경로의 `draws=65,025`와 출력 동일성으로 유지한다.

---

## 5. Phase 5 인계와 게이트 판정

| Phase 5 후보 | 측정 근거 | 판정·우선순위 | 인계할 단계 |
|---|---|---|---|
| **indirect / GPU driven** | 10만 instanced shadow off: record 12.643→7.082ms, gpu 14.378→8.632ms. shadow on: shadow pass 100,000 draw, record 18.073ms, shadowGpu 11.099ms. `cpu submit`은 0.04ms로 비병목 | **최우선**. shadow pass의 10만 draw와 본 패스 draw 기록을 함께 줄인다. `cpu submit`보다 `record`가 병목이므로 indirect draw 인수 작성·GPU 제출 경로를 우선 비교한다 | 5-B |
| **bindless / descriptor indexing** | 재질 1→8: materialBinds 1→8, descriptorUpdates 18→21, peak GPU 5.95→21.95MiB. 8개에서는 record 1.1ms로 비병목. 10만 fixture는 단일 재질 | **중간**. 64 재질 fixture에서 descriptor binds·메모리·record를 먼저 측정한 뒤 도입한다. 재질 descriptor 수명 계약이 선행 조건 | 5-A |
| **async compute / 전용 transfer queue** | steady-state submit 0.04ms, graph 0.02ms, batch 4.1ms, 인스턴스 업로드 7.55MiB/프레임. 현재 compute 패스 없음 | **낮음~중간**. 100k 프레임에서 전용 큐가 숨길 만한 compute/transfer 병목이 아직 측정되지 않았다. 5-B 이후 업로드·후처리 compute 구간을 분리 측정해 결정한다 | 5-C |
| **CSM / 다중 그림자** | shadow 2048 한 장이 shadowGpu 11ms·32MiB. 10만 캐스터에서 shadow pass 자체가 이미 커서 CSM은 맵 수와 패스를 배로 늘린다 | **후속/5-D 후보**. 단일 방향광 품질 요구가 생길 때까지 기본값으로 넣지 않는다. 먼저 shadow pass draw 비용을 줄인다 | Phase 5 이후 또는 5-D |
| **IBL / 환경광** | 현재 조명 on/off 차이는 단색 fixture에서 반복 편차 범위. 상수 ambient만 있고 IBL 없음. GPU frame 8.6~18.2ms | **품질 주도**. 성능 병목이라기보다 환경광 품질 요구로 5-D에서 도입하고 on/off·해상도 비용을 측정한다 | 5-D |
| **후처리(bloom/tonemap/FXAA/TAA)** | 후처리 패스 없음. 1280x720에서 GPU frame 8.6~18.2ms. 후처리 기준선 없음 | **5-D 후보**. IBL 이후 패스 그래프에 추가하고 해상도·on/off 비용과 품질 차이를 잰다. FXAA/TAA는 후속 후보 | 5-D |

### 게이트 D — Phase 5 인계 판정

**통과 — Phase 5로 진행한다.**

- 10만 오브젝트에서 instancing이 `draws=98,910 → 1`, `cpu record`, `gpu frame`을 줄이고 visible 집합과 출력을 유지했다(4-D3).
- 같은 빌드에서 `objects 100000` per-object 회귀 기준선(`draws=65,025`)과 instanced 비교 결과를 확보했다.
- 병목 판정: **본 패스 draw 기록은 instancing으로 해결됐고, 남은 병목은 100,000 draw를 기록하는 shadow pass와 명령 기록 비용이다.**
  Phase 5-B에서 shadow pass를 포함한 indirect/GPU driven을 최우선으로 검증한다.
- 지원 제한: 현재 환경은 WSLg dzn으로 immediate가 Fifo로 폴백되고, 100k fixture는 단일 단색 재질이다.
  절대 시간은 다른 GPU/드라이버로 옮기지 않고, 같은 환경의 비교와 불변식(`draws == batches`, `pipelineCreates=0`)으로 판정한다.

---

## 6. 4-D4 완료 조건 판정

| 완료 조건 | 판정 | 근거 |
|---|---|---|
| 10만 오브젝트 per-object vs instanced를 같은 조건으로 3회 이상 비교했다 | 통과 | §4.1 8조합 × 3회, §4.2 비교표 |
| 재질·조명·그림자 on/off를 함께 쟀다 | 통과 | §4.1 조명·그림자 8조합, §4.3 재질 1/8 × 조명 on/off |
| 환경·콘텐츠 해시·해상도·present를 기록했다 | 통과 | §1 환경 표, fixture hash 3종, 1280x720, immediate→Fifo 폴백 |
| Phase 5 후보를 측정 근거와 함께 남겼다 | 통과 | §5 후보별 근거·우선순위·인계 단계 |
| draw 수·`cpu record`·`cpu submit`·`gpu frame`·p50/p95·메모리 표가 있다 | 통과 | §4.1~§4.4 표 |
| 기존 10만 삼각형 모드 회귀 결과가 같은 빌드에 있다 | 통과 | §4.5 `draws=65,025`, cpu/gpu p50/p95, gpu 10.227ms |
| 게이트 판정이 있다 | 통과 | §5 게이트 D — Phase 5 진행 |

---

## 7. 한계와 후속 확인

- dzn은 비conformant Vulkan 구현이며 immediate가 Fifo로 폴백된다. 프레임 예산 판정에는 `gpu frame`과 `cpu record`를 사용하고, fps는 참고값으로만 본다.
- 10만 장면은 30/60 프레임으로 측정했다. 300프레임 기준선이 필요하면 같은 명령에서 `--warmup 60 --frames 300`으로 다시 잴 수 있다.
- 10만 fixture는 단일 메시·단일 단색 재질이라 lighting/재질 수 효과를 분리하기에 작다. 재질 수 확장 측정은 4-B4와 §4.3 기본 데모로 보완했고, 64 재질은 5-A에서 다시 잰다.
- shadow pass는 현재 per-object 경로만 사용한다. instanced shadow pass는 Phase 5-B에서 우선 검토할 부채다.
- `peak GPU` 필드는 mesh·texture 레지스트리 기준이며, instance buffer·shadow map·transient는 §4.4에 별도 표로 기록했다.
- 인스턴스 업로드 memcpy와 배치 생성의 세부 비용은 `batch` 구간(4.1ms)과 `instanceUploadBytes`(7.55MiB/프레임)로 관찰했다. 업로드 memcpy 자체를 분리 계측하는 작업은 4-D5 또는 Phase 5-C에서 검토한다.
