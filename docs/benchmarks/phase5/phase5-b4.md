# Phase 5 5-B4 — 간접 드로우 측정

> 측정일: 2026-12-25  이 문서는 [phase5.md](../../roadmap/phase5.md) 5-B4의 산출물이다.
> 같은 카메라·콘텐츠에서 per-object(`--indirect off`)와 간접 드로우(`--indirect on`)를
> draw 수 스윕으로 비교하고 기본값과 게이트 B 판정을 정한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 간접 드로우가 draw 수를 줄이나? | 모든 조합에서 `draws == indirectDraws` (예: 48→48, 676→676, 996→996) | 오브젝트별 push constant 차이 때문에 간접 명령도 `drawCount=1`로 하나씩 제출한다 |
| `cpu submit`이 줄어드나? | 인덱스 경로 4/4 감소(0.123→0.118, 0.145→0.125, 0.144→0.143, 0.130→0.120ms), 비인덱스 경로 3/4 감소·12 draw에서 0.127→0.140ms로 증가 | 감소 폭이 0.001~0.020ms로 작고 일관되지 않다. `cpu submit`은 병목이 아니다 |
| `cpu record`는? | 모든 on 조합에서 증가 (비인덱스 1.490→2.016 ~ 3.532→5.342ms, 인덱스 1.511→2.739 ~ 4.158→6.724ms) | 5-B3 검증용 동기 compute 제출과 fence 대기가 매 프레임 `record`에 포함된다 |
| `gpu frame`은? | 경로와 draw 수에 따라 증가·감소가 섞임 (유의미한 추세 없음) | dzn 비conformant 구현과 timestamp 분산의 영향이 크다 |
| `instances / draw`는? | 모든 조합 **1.00** | `--instancing off --multidraw off`에서 draw 하나가 오브젝트 하나를 그린다 |
| 출력과 검증은? | 16개 스윕 캡처 쌍과 demo 캡처 쌍 모두 `maxDiff=0`, diffPixels **0/921600**, 검증 오류 0 | per-object와 간접 경로가 같은 visible 집합·같은 화면을 만든다 |
| 기본값은? | **`indirect = false` 유지** (`--indirect on`은 opt-in) | `cpu submit` 이득이 작고 `cpu record`가 증가해 기본 on으로 전환할 근거가 없다 |
| 5-B4 완료 조건 | 비교 표·기본값·출력 일치 확인. `cpu submit`은 부분 감소, 게이트 B는 "이득 미미" 분기 | **조건부 통과 / 게이트 B 적용** |

핵심 한 줄: **"간접 드로우는 출력 검증과 소폭의 `cpu submit` 감소를 보였지만, 오브젝트별 간접 제출과 동기 compute 검증 때문에 `cpu record`가 증가하므로 기본 off를 유지하고 5-C4~C6에서 비동기 간접 인수·GPU 컬링·다중 간접 드로우로 보완한다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 x86_64 (WSLg) |
| GPU | Microsoft Direct3D12 (NVIDIA GeForce RTX 4060) — dzn Vulkan 1.2.363 (비conformant) |
| 빌드 | GCC C++20 Debug (`build/gcc`), `VK_LAYER_KHRONOS_validation` 활성화 |
| 해상도 / swapchain | 1280x720 |
| present 요청 | `--present immediate` (WSLg에서 Fifo로 폴백, 60fps 상한) |
| 워밍업 / 측정 | 90 / 300 프레임 |
| 비인덱스 스윕 | `--scene objects --objects N --bindless off --instancing off --multidraw off` |
| 인덱스 스윕 | `--scene instances --instances N --bindless off --instancing off --multidraw off --shadow off` |
| N | 12 / 48 / 384 / 1000 요청 |
| 콘텐츠 | `objects`: clip 공간 단위 삼각형(비인덱스). `instances`: 공유 큐브 메시(24 정점·36 인덱스) |
| 카메라 | 기본 demo 카메라(eye 0,2,4 → target 0,0,0, FOV 60°, near 0.1, far 100) |
| 캡처 | 제시 프레임 389, PPM을 `tools/compare_frames.py`로 비교 |

`--bindless off`는 큰 오브젝트 수 스윕에서 레인 로컬 재질 배열 상한(63개)에 걸리지 않고
간접 경로만 비교하기 위해 고정했다. `--instancing off --multidraw off`는 비교 대상을
per-object 경로와 간접 경로로 한정한다. 그래서 배치가 없고 `result.instancesPerDraw`는 0이며,
이 문서의 `instances / draw`는 `result.instances / result.draws`로 계산한 값이다.

`--scene objects`는 클립 공간 배치의 컬링 결과에 따라 요청 수보다 적게 보이는 경우가 있다.
아래 표의 `draws`는 실제 visible 수이다.

---

## 2. 지표 정의

| 지표 | 정의 |
|---|---|
| `draws` / `subDraws` | `result.draws` / `result.subDraws`. 현재 간접 명령은 오브젝트당 하나라 둘이 같다 |
| `indirectDraws` | `drawIndirect`/`drawIndexedIndirect`로 제출한 draw 수 (`result.indirectDraws`) |
| `instances / draw` | `result.instances / result.draws` (배치가 없어 `instancesPerDraw`는 0) |
| `cpu record` / `cpu submit` | profiler `record` / `submit` 구간의 p50/p95 (ms) |
| `gpu frame` | timestamp 기반 GPU 프레임 시간의 p50/p95 (ms) |
| `indirectUploadBytes` | CPU `IndirectPath`가 업로드한 간접 draw 인수 바이트 (`result.indirectUploadBytes`) |
| `indirectBuffers` / `indirectBufferBytes` | 간접 업로더가 할당한 버퍼 수와 바이트 (`result.indirectBuffers`, `result.indirectBufferBytes`) |
| 시각적 차이 | 같은 프레임 PPM 두 장을 `tools/compare_frames.py`로 비교한 `maxDiff`, `diffPixels` |

---

## 3. 측정 명령

```bash
BIN=build/gcc/apps/sandbox/sandbox
COMMON="--benchmark --present immediate --warmup 90 --frames 300 --log-level info"

# 비인덱스: per-object vs 간접
for n in 12 48 384 1000; do
  for mode in off on; do
    $BIN $COMMON --scene objects --objects $n --bindless off \
      --instancing off --multidraw off --indirect $mode \
      --capture-frame 389 --capture plain_n${n}_${mode}.ppm \
      --report-json plain_n${n}_${mode}.json
  done
  python3 tools/compare_frames.py plain_n${n}_off.ppm plain_n${n}_on.ppm
done

# 인덱스: per-object vs 간접
for n in 12 48 384 1000; do
  for mode in off on; do
    $BIN $COMMON --scene instances --instances $n --bindless off \
      --instancing off --multidraw off --shadow off --indirect $mode \
      --capture-frame 389 --capture indexed_n${n}_${mode}.ppm \
      --report-json indexed_n${n}_${mode}.json
  done
  python3 tools/compare_frames.py indexed_n${n}_off.ppm indexed_n${n}_on.ppm
done

# 텍스처·재질 demo 보조 검증 (60/20)
for mode in off on; do
  $BIN --benchmark --present immediate --warmup 20 --frames 60 --log-level info \
    --scene demo --materials 8 --bindless off --instancing off --multidraw off \
    --shadow off --indirect $mode --capture-frame 39 --capture demo_${mode}.ppm \
    --report-json demo_${mode}.json
done
python3 tools/compare_frames.py demo_off.ppm demo_on.ppm
```

각 조합은 한 번 측정했으며 표의 값은 그 실행의 p50/p95이다.
`--report-json`의 `settings.indirect`, `result.*`, `segments`, `cpuMs`, `gpuMs`가 같은 값을 남긴다.

---

## 4. 결과

### 4.1 비인덱스 스윕 (`--scene objects`)

| 요청 N | indirect | draws | indirectDraws | instances / draw | upload B | 간접 버퍼 | cpu record p50/p95 | cpu submit p50/p95 | gpu frame p50/p95 |
|---:|:---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 12 | off | 12 | 0 | 1.00 | 0 | 0 | 1.490 / 1.760ms | 0.127 / 0.189ms | 0.322 / 0.996ms |
| 12 | on | 12 | 12 | 1.00 | 192 | 1개 / 32 MiB | 2.016 / 2.702ms | 0.140 / 0.193ms | 0.226 / 0.413ms |
| 48 | off | 48 | 0 | 1.00 | 0 | 0 | 2.319 / 2.639ms | 0.132 / 0.193ms | 0.196 / 0.309ms |
| 48 | on | 48 | 48 | 1.00 | 768 | 1개 / 32 MiB | 2.907 / 3.474ms | 0.123 / 0.184ms | 0.220 / 0.452ms |
| 384 | off | 256 | 0 | 1.00 | 0 | 0 | 2.718 / 3.383ms | 0.139 / 0.205ms | 0.461 / 0.741ms |
| 384 | on | 256 | 256 | 1.00 | 4,096 | 1개 / 32 MiB | 4.184 / 6.893ms | 0.138 / 0.208ms | 0.416 / 0.686ms |
| 1000 | off | 676 | 0 | 1.00 | 0 | 0 | 3.532 / 4.612ms | 0.121 / 0.203ms | 0.465 / 0.891ms |
| 1000 | on | 676 | 676 | 1.00 | 10,816 | 1개 / 32 MiB | 5.342 / 8.052ms | 0.118 / 0.197ms | 0.304 / 0.413ms |

### 4.2 인덱스 스윕 (`--scene instances --shadow off`)

| 요청 N | indirect | draws | indirectDraws | instances / draw | upload B | 간접 버퍼 | cpu record p50/p95 | cpu submit p50/p95 | gpu frame p50/p95 |
|---:|:---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 12 | off | 12 | 0 | 1.00 | 0 | 0 | 1.511 / 2.234ms | 0.123 / 0.180ms | 0.397 / 0.509ms |
| 12 | on | 12 | 12 | 1.00 | 240 | 1개 / 40 MiB | 2.739 / 3.096ms | 0.118 / 0.179ms | 0.764 / 1.168ms |
| 48 | off | 48 | 0 | 1.00 | 0 | 0 | 2.362 / 2.577ms | 0.145 / 0.176ms | 0.882 / 1.264ms |
| 48 | on | 48 | 48 | 1.00 | 960 | 1개 / 40 MiB | 3.677 / 4.172ms | 0.125 / 0.169ms | 0.948 / 1.264ms |
| 384 | off | 384 | 0 | 1.00 | 0 | 0 | 2.928 / 3.257ms | 0.144 / 0.177ms | 0.322 / 0.847ms |
| 384 | on | 384 | 384 | 1.00 | 7,680 | 1개 / 40 MiB | 4.414 / 5.274ms | 0.143 / 0.193ms | 0.302 / 0.988ms |
| 1000 | off | 996 | 0 | 1.00 | 0 | 0 | 4.158 / 4.556ms | 0.130 / 0.168ms | 0.679 / 1.210ms |
| 1000 | on | 996 | 996 | 1.00 | 19,920 | 1개 / 40 MiB | 6.724 / 7.407ms | 0.120 / 0.171ms | 0.542 / 0.626ms |

### 4.3 해석

- 모든 조합에서 `draws == subDraws == indirectDraws == instances`이고 `instances / draw = 1.00`이다.
  현재 `ScenePass`는 오브젝트마다 다른 push constant를 기록하므로 간접 명령도 `drawCount=1`로
  하나씩 제출한다. 따라서 5-B2의 계약대로 draw 수 자체는 per-object 경로와 같다.
- `indirectUploadBytes`는 비인덱스에서 draw당 16바이트(12→192, 676→10,816), 인덱스에서
  draw당 20바이트(12→240, 996→19,920)로 정확히 선형이다.
- `cpu submit` p50은 인덱스 경로 4개 모두와 비인덱스 경로 3개에서 감소했지만, 폭이
  0.001~0.020ms이고 비인덱스 12 draw에서는 0.127→0.140ms로 증가했다. p95도 조합에 따라
  증가·감소가 섞여 일관된 이득으로 보기 어렵다.
- `cpu record`는 모든 on 조합에서 0.5~2.6ms 증가했다. 5-B3 검증용 `IndirectGpuWriter::prepare()`가
  매 프레임 compute를 전용 command buffer에 동기 제출하고 `waitFence`까지 수행하는 비용이
  `record`에 포함되기 때문이다.
- `gpu frame` p50은 경로와 draw 수에 따라 증가·감소가 섞여 있어 추세를 읽기 어렵다.
  dzn 비conformant 환경과 timestamp 분산이 크므로 이 표는 상대 비교의 참고값으로만 쓴다.
- 간접 버퍼는 비인덱스 32 MiB(2 × 16 슬롯 × 131,072 draw × 16B), 인덱스 40 MiB
  (2 × 16 슬롯 × 131,072 draw × 20B)로 한 번 할당되고 이후 재할당되지 않는다
  (`indirectAllocations=1`, `indirectBuffers=1`).

### 4.4 기본값과 게이트 B 판정

- **기본값:** `RenderFeatures::indirect = false`를 유지한다. `--indirect on`은 비교·검증용
  opt-in이다. `cpu record`가 증가하고 `cpu submit` 이득이 작아 기본 on으로 전환할 근거가 없다.
- **게이트 B:** 출력 정확성·검증 오류 0은 통과했지만 `cpu submit` 감소가 미미하고
  `cpu record`가 증가하므로 "간접 드로우 이득이 미미하다 → 5-C에서 GPU 구동 제출을 보완한 뒤
  재측정한다" 분기를 적용한다. 동기 compute 제출·fence 대기는 5-C4의 비동기 간접 인수·GPU 컬링에서
  제거하고, 다중 간접 드로우를 5-C5에서 추가한 뒤 5-C6에서 고 draw 수까지 재측정한다.

---

## 5. 검증

- 8개 스윕 조합(비인덱스 4쌍·인덱스 4쌍) 모두 `maxDiff=0`, `diffPixels=0/921600`으로
  per-object와 간접 경로의 프레임이 일치했다.
- 보조 demo 검증(`--scene demo --materials 8 --bindless off --shadow off`)에서도
  `draws=48`, `indirectDraws=48`, `indirect gpu writer active: plain=48 indexed=0 mismatchBytes=0`,
  `maxDiff=0`, `diffPixels=0/921600`을 확인했다.
- 16개 스윕 실행과 demo 2개 실행 모두 `exit 0`, `status=ok`, `[ERROR]` 0건,
  `pipelineCreates=0`이다.
- 모든 스윕 실행에서 `indirect` on/off와 무관하게 `draws`, `subDraws`, `instances`가 같고,
  `mismatchBytes=0`으로 CPU 경로와 GPU 작성 경로의 인수 바이트가 일치했다.
- `tools/linux/verify-module.sh sandbox` 31/31, `renderer` 127/127, `engine` 31/31이 통과했다.

---

## 6. 한계

- 측정은 GCC Debug 빌드와 검증 레이어 ON에서 수행했다. 절대 CPU/GPU 시간보다 같은 조건의
  상대 비교로 판단한다. (5-A4와 같은 빌드·환경 기준)
- WSLg dzn Vulkan은 비conformant 구현이고 `--present immediate`가 Fifo로 폴백되어 fps는
  60fps 상한에 가깝다. 프레임 예산 판단은 `cpu record`, `cpu submit`, `gpu frame` p50/p95를 쓴다.
- 5-B3 검증 경로가 아직 compute를 동기 제출하고 fence를 기다리므로 on 비용에는 CPU·GPU
  검증 동기화가 포함된다. 이 비용은 5-C4 비동기 간접 인수·GPU 컬링 전환 뒤 5-C6에서 재측정해야 한다.
- per-object push constant 차이 때문에 간접 draw는 여전히 draw당 한 번 제출된다.
  draw 수 자체를 줄이는 multi-draw indirect는 per-object 데이터를 push constant 밖으로 옮기는
  별도 설계가 필요하므로 이번 스텝 범위에 포함하지 않는다. 5-C5에서 storage buffer 기반 배치로 다룬다.
