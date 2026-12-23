# Phase 4 4-C4 — 그림자 품질·비용 측정

> 측정일: 2026-12-19  이 문서는 [phase4.md](../../roadmap/phase4.md) 4-C4의 산출물이다.
> 같은 `shadow-fixture`에서 그림자 off/on, 해상도 1024/2048/4096, PCF on/off의 비용과 시각적 차이를 비교하고 기본값을 정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 그림자 on/off가 출력을 바꾸나? | off 대비 2048·PCF on에서 diffPixels **1.6923%** (15,596/921,600, maxDiff 150) | 그림자 패스가 실제 출력에 반영된다 |
| 해상도 비용은? | 그림자 메모리 **8/32/128 MiB**, `shadow gpu` p50 **0.025/0.061/0.230ms** (PCF on) | 4096은 2048보다 메모리 4배, 패스 GPU 3.8배다 |
| 해상도 품질 차이는? | 1024↔2048 diffPixels **0.8496%**, 2048↔4096 **0.1925%** (PCF on) | 2048에서 대부분의 품질 차이가 줄고, 4096 이득은 작다 |
| PCF 비용·품질은? | 2048에서 PCF on/off diffPixels **0.1942%**, `shadow gpu` p50 0.061 vs 0.052ms | 비용 증가가 작고 경계 품질을 위해 on을 유지한다 |
| 기본값과 예산은? | 기본 **2048·PCF on**, `gpu frame` p50 **0.390ms**, `cpu record` p50 **0.254ms**, 그림자 메모리 **32 MiB** | 60fps 예산 16.7ms 안에 큰 여유가 있다 |
| 4-C4 완료 조건 | 비교 표·기본값 결정·기본 설정 예산 확인 | **통과** |

핵심 한 줄: **"그림자 기본값은 2048·PCF on이 적정하며, 32 MiB와 0.390ms GPU frame으로 예산 안에 있고 4096은 비용 대비 이득이 작다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 (WSLg, Wayland/libdecor) |
| GPU | Microsoft Direct3D12 (NVIDIA GeForce RTX 4060) — WSLg dzn Vulkan (비conformant 경고 있음) |
| 빌드 | Clang 18.1.3, C++20, RelWithDebInfo (`NXT_BUILD_TESTS=OFF`, `-O2 -g -DNDEBUG`) |
| 검증 레이어 | OFF (성능 측정). 정확성은 Debug 빌드(검증 레이어 ON) 결과를 인용한다(§5) |
| 해상도 / swapchain | 1280x720 / images=4 |
| present 요청 | immediate (드라이버가 Fifo로 폴백, 60fps 상한) |
| 깊이 형식 | 그림자 맵 `D32_SFLOAT_S8_UINT` (8 bytes/texel) |
| 워밍업 / 측정 | 60 / 300 프레임 |
| 반복 | 조합마다 3회, 표의 값은 중앙값 |
| 콘텐츠 | `--scene shadow-fixture`, fixture hash `2d46d588c5bf66d7` |
| 오브젝트 | 4개 (8x8m 바닥, 중앙 상자, 얇은 수직 판, 먼 상자), 메시 4·재질 4, 모든 불투명 물체가 캐스터 |
| 방향광 | 고도 45°·방위각 30°, 백색, 세기 3.0, ambient 0.03 |
| 카메라 | eye=(0,2,4), target=(0,0,0), up=+Y, FOV 60°, near 0.1, far 100 |

- `--shadow` 기본 토글은 기존 계약대로 off(옵트인)로 두고, 그림자를 켰을 때의 기본값을 2048·PCF on으로 정했다.
- 그림자 bias 상수는 `biasConstant=1.230`, `biasSlope=1.750`, `biasClamp=0.000`, `normalOffset=0.001`이며 `--report-json`의 `shadow` 객체에 기록된다.
- 이 호스트의 GCC 13.3 `-O2` 빌드는 변경과 무관한 기존 `Mat4` 곱셈 벡터화 경로에서 정렬 예외로 종료되어,
  같은 RelWithDebInfo 최적화 수준의 Clang 18.1.3으로 측정했다.

---

## 2. 지표 정의

| 지표 | 정의 | 읽는 법 |
|---|---|---|
| `shadow gpu` | 그림자 패스 시작/끝 timestamp 차이의 p50/p95 | 그림자 깊이 패스의 GPU 시간. shadow off면 `n/a` |
| `gpu frame` | 프레임 시작/끝 timestamp 차이의 p50/p95 | 그림자 패스를 포함한 전체 GPU 프레임 시간 |
| `cpu record` | profiler `record` 구간 p50/p95 | draw·그림자 패스를 명령 버퍼에 기록하는 CPU 시간 |
| 그림자 메모리 | `resolution × resolution × 8 bytes` 명목 GPU 메모리 | `D32_SFLOAT_S8_UINT` 기준. 할당 정렬 오버헤드는 제외 |
| 시각적 차이 | 같은 프레임 PPM 두 장을 `tools/compare_frames.py`로 비교한 `maxDiff`, `diffPixels`/921,600 비율 | `tolerance=0`, 채널 차이가 1 이상인 픽셀을 센다 |

- `--report-json`의 `shadow.resolution`, `shadow.memoryBytes`, `shadow.gpuP50Ms`, `shadow.gpuP95Ms`와 로그의 `shadowResolution`, `shadowBytes`, `shadowGpu p50/p95`로 같은 값을 남긴다.
- `shadow off`의 해상도·메모리는 0이며 GPU 시간은 `null`/`n/a`이다.
- 그림자 on에서 프레임 그래프는 4패스(shadow → sky → scene → grid), 배리어 7회다.
  shadow off는 3패스, 배리어 5회다.

---

## 3. 측정 명령

```bash
cmake -S . -B build/bench-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNXT_BUILD_TESTS=OFF \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_STANDARD=20 -DCMAKE_CXX_STANDARD_REQUIRED=ON
cmake --build build/bench-clang --target sandbox -j22

BIN=build/bench-clang/apps/sandbox/sandbox
COMMON="--scene shadow-fixture --benchmark --present immediate --log-level info --warmup 60 --frames 300"

# 조합마다 3회 실행, 중앙값 사용
$BIN $COMMON --shadow off --report-json off.json
for size in 1024 2048 4096; do
  for pcf in on off; do
    $BIN $COMMON --shadow on --shadow-size $size --shadow-pcf $pcf \
      --report-json "${size}_pcf_${pcf}.json"
  done
done

# 시각 비교용 PPM 캡처 (조합마다 같은 프레임)
$BIN --scene shadow-fixture --benchmark --present immediate --log-level error \
  --warmup 10 --frames 5 --capture-frame 12 --capture out.ppm \
  --shadow on --shadow-size 2048 --shadow-pcf on

python3 tools/compare_frames.py off.ppm 2048_pcf_on.ppm
python3 tools/compare_frames.py 2048_pcf_on.ppm 2048_pcf_off.ppm
```

- 캡처 PPM은 1280x720(921,600픽셀)이며 모든 조합에서 같은 카메라·프레임을 사용했다.
- 성능 측정은 각 조합 300프레임을 3회 반복해 중앙값을 사용했다.

---

## 4. 결과

### 4.1 비교 표 — off/on × 해상도 × PCF

| 조합 | 해상도 | PCF | 그림자 메모리 | shadow gpu p50 / p95 | gpu frame p50 / p95 | cpu record p50 / p95 | off 대비 diffPixels (비율, maxDiff) |
|---|---:|---|---:|---:|---:|---:|---:|
| shadow off | 0 | - | 0 B | n/a | 0.244 / 0.428ms | 0.232 / 0.346ms | 기준 |
| shadow on | 1024 | on | 8 MiB | 0.025 / 0.035ms | 0.426 / 0.595ms | 0.258 / 0.416ms | 21,053 (2.2844%, 150) |
| shadow on | 1024 | off | 8 MiB | 0.016 / 0.031ms | 0.258 / 0.516ms | 0.248 / 0.360ms | 13,988 (1.5178%, 150) |
| shadow on | 2048 | on | 32 MiB | 0.061 / 0.094ms | 0.390 / 0.622ms | 0.254 / 0.359ms | 15,596 (1.6923%, 150) |
| shadow on | 2048 | off | 32 MiB | 0.052 / 0.131ms | 0.316 / 0.803ms | 0.260 / 0.372ms | 14,036 (1.5230%, 150) |
| shadow on | 4096 | on | 128 MiB | 0.230 / 0.574ms | 0.694 / 1.726ms | 0.254 / 0.357ms | 14,436 (1.5664%, 150) |
| shadow on | 4096 | off | 128 MiB | 0.218 / 0.390ms | 0.603 / 1.020ms | 0.246 / 0.385ms | 14,029 (1.5222%, 150) |

- 그림자 메모리는 해상도 제곱에 비례해 8/32/128 MiB이며, `--report-json`에도 같은 값이 기록된다.
- 모든 조합에서 `draws=4`, `materialBinds=1`, `descriptorUpdates=17`, `pipelines=2`, `pipelineCreates=0`으로 draw·자원 상태가 같다.
- `cpu frame` p50은 0.899~0.948ms 범위로 전체 조합이 비슷하고, 그림자 비용은 주로 GPU 패스에서 나타난다.
- shadow on의 `gpu frame` p50은 0.258~0.694ms, shadow off는 0.244ms다.
  4096으로 갈 때 `shadow gpu` p50이 2048의 약 3.8배(0.230 vs 0.061ms)로 늘고 `gpu frame` p50도 0.694ms까지 오른다.
  반면 1024는 2048보다 조금 싸지만 품질 차이가 더 크다(§4.2).

### 4.2 시각적 차이와 해상도·PCF 비교

| 비교 | maxDiff | diffPixels / 921,600 | 비율 |
|---|---:|---:|---:|
| 1024 PCF on vs off | 81 | 7,578 | 0.8223% |
| 2048 PCF on vs off | 71 | 1,790 | 0.1942% |
| 4096 PCF on vs off | 71 | 541 | 0.0587% |
| 2048 PCF on vs 1024 PCF on | 98 | 7,830 | 0.8496% |
| 2048 PCF on vs 4096 PCF on | 71 | 1,774 | 0.1925% |

- shadow off와 shadow on의 차이는 1.5~2.3% 픽셀로, 그림자 패스가 화면에 뚜렷하게 반영된다.
- 같은 해상도에서 PCF on/off 차이는 1024에서 0.8223%, 2048에서 0.1942%, 4096에서 0.0587%로 해상도가 높을수록 줄어든다.
  PCF는 경계 품질을 위한 비용이며, 2048에서는 `shadow gpu` p50 0.061 vs 0.052ms, `gpu frame` p50 0.390 vs 0.316ms로 증가폭이 작다.
- 2048↔4096 차이는 0.1925%로 1024↔2048 차이 0.8496%의 약 1/4이다.
  4096은 메모리 4배·`shadow gpu` 약 3.8배를 쓰면서 시각적 이득이 작으므로 기본값으로 선택하지 않는다.

### 4.3 기본값 선택과 예산 판정

| 항목 | 선택 | 근거 |
|---|---|---|
| 그림자 해상도 | **2048** | 1024 대비 품질 차이를 줄이고, 4096 대비 메모리 1/4·패스 GPU 약 1/3.8로 저렴 |
| PCF | **on (3×3)** | 경계 품질을 유지하면서 비용 증가가 작음. 4-C 제약의 3×3 PCF 기준 유지 |
| shadow 토글 기본값 | 기존대로 **off (옵트인)** | 기존 기본 데모 출력과 CLI 계약을 바꾸지 않음. 켰을 때의 기본값이 2048·PCF on |
| bias | 기존 상수 유지 | `biasConstant=1.230`, `biasSlope=1.750`, `biasClamp=0`, `normalOffset=0.001` |

- 기본 설정(2048·PCF on)은 `shadow gpu` p50 0.061ms, `gpu frame` p50 0.390ms, `cpu record` p50 0.254ms, 그림자 메모리 32 MiB다.
- 60fps 프레임 예산 16.7ms 대비 GPU frame p50은 약 2.3%, shadow GPU p50은 약 0.37%로 충분히 예산 안에 있다.
- 모든 조합(4096 포함)이 16.7ms 안에 있지만, 기본 설정은 품질·비용 균형에서 2048·PCF on이 가장 적절하다.
- 측정 중 `fps`는 61.7 수준으로 present의 Fifo 폴백 상한에 가까우며, 정지 예산 판정은 timestamp GPU frame과 CPU record 시간으로 했다.

---

## 5. 검증

### 5.1 단위 테스트

- `tools/linux/verify-module.sh renderer` — 94/94 통과
- `tools/linux/verify-module.sh engine` — 29/29 통과
- `tools/linux/verify-module.sh sandbox` — 20/20 통과
- 추가 테스트: `shadowMapMemoryBytes(1024/2048/4096)` = 8/32/128 MiB, `FrameStats`의 `shadowTimed` 표본 중앙값/p95 집계.

### 5.2 Debug 빌드 + 검증 레이어

- Debug 빌드에서 `VK_LAYER_KHRONOS_validation` 활성화를 확인하고 shadow off, 1024/2048/4096 × PCF on/off 7개 조합을 각 30프레임 실행했다.
- 7개 실행 모두 `exit 0`, `[ERROR]` 0건, VUID/검증 오류 0건이었다.
- 결과 줄의 `shadowResolution`/`shadowBytes`가 0/0, 1024/8 MiB, 2048/32 MiB, 4096/128 MiB로 설정과 일치했고,
  shadow on에서 `graphPasses=4`, `barriers=7`, shadow off에서 `graphPasses=3`, `barriers=5`를 확인했다.
- 모든 실행에서 `pipelineCreates=0`을 확인했다.

### 5.3 계측·리포트 확인

- `--report-json`의 `shadow` 객체에 `enabled`, `resolution`, `memoryBytes`, `gpuP50Ms`, `gpuP95Ms`가 기록되고,
  shadow off에서는 GPU 시간이 `null`로 나온다.
- `shadow off` 프레임에서도 timestamp query pool을 읽을 수 있는 상태를 유지해 검증 레이어 오류가 없다.

---

## 6. 4-C4 완료 조건 판정

| 완료 조건 | 판정 | 근거 |
|---|---|---|
| shadow off/on, 1024/2048/4096, PCF on/off 비교 표가 있다 | 통과 | §4.1 7개 조합, 3회 반복 중앙값 |
| `shadow gpu`, `gpu frame`, `cpu record`, 그림자 메모리, 시각적 차이를 기록했다 | 통과 | §4.1·§4.2와 JSON/로그 필드 |
| 기본값이 정해졌다 | 통과 | 그림자 해상도 2048, PCF on 유지, shadow 토글은 옵트인 off |
| 기본 설정이 프레임 예산 안이다 | 통과 | 기본 on 설정 GPU frame p50 0.390ms / cpu record 0.254ms < 16.7ms, 그림자 메모리 32 MiB |

**게이트 C 판정: 통과 — 4-D로 진행한다.**

- 그림자 출력은 off/on 차이와 시각 비교로 확인했고, bias 상수는 리포트에 기록되며, 수명은 4-C3에서 persistent 자원으로 검증했다.
- Debug 검증 레이어 실행에서 검증 오류 0건이다.
- 기본 설정이 16.7ms 예산 안에 들어 그림자 비용 때문에 해상도·PCF를 더 줄일 필요가 없다.
  4096은 비용 대비 이득이 작아 기본값에서 제외하고, CSM은 도입하지 않는다(후속 Phase 후보로만 남김).

---

## 7. 한계

- WSLg dzn Vulkan은 비conformant 환경이라 절대 시간은 다른 GPU/드라이버에 그대로 옮기지 않는다.
  조합 간 상대 비교와 불변식(해상도·메모리·파이프라인 생성 0·검증 오류 0)으로 판정했다.
- 4개 오브젝트의 소규모 fixture이고 GPU timestamp 해상도가 마이크로초 단위 이하 구간에서는 오차가 있다.
  1024/2048의 `shadow gpu` p50 차이처럼 작은 수치는 반복 편차 범위로 해석한다.
- `fps`는 immediate 요청이 Fifo로 폴백되어 60fps 상한에 가까우므로, 프레임 예산 판정에는 `gpu frame`과 `cpu record`를 사용했다.
- 그림자 메모리는 `resolution² × 8B` 명목 값이며 드라이버 할당 정렬·오버헤드는 포함하지 않는다.
- GCC 13.3 RelWithDebInfo 빌드의 기존 `Mat4` 벡터화 문제는 이 단계 범위 밖이므로 수정하지 않았고, 측정은 Clang 18.1.3으로 수행했다.
