# Phase 6 6-C4 — 과학 데이터 측정

> 측정일: 2027-01-02 · 로드맵 [phase6.md](../../roadmap/phase6.md) 6-C4의 결과물이다.
> 성능 표는 RelWithDebInfo에서, 정확성·검증은 Debug+검증 레이어에서 측정한다.

---

## 0. 한눈에 본 결과

| 질문 | 결과 | 의미 |
|---|---|---|
| 요청 반환 지연이 데이터 크기에 비례하는가? | raw3 2KiB(8³)~16MiB(256³ uint8, 디코딩 64MiB)과 32³ CSV에서 `requestLatency`는 0.004~0.005ms(RelWithDebInfo), Debug 0.017~0.019ms로 거의 같다 | `requestDataset()`은 worker 제출만 하고 반환한다. 파일 읽기·파싱·디코딩은 로딩 worker에서 진행된다 |
| 데이터 크기·포맷이 비용에 주는 영향은? | 8³ raw3 2,149B는 `ready` 92ms, 256³ uint8 16,777,321B(디코딩 67,108,864B=64MiB)는 `ready` 129ms다. 32³ CSV 117,269B는 raw 32³ 131,176B보다 `ready`가 132ms 대 101ms로 크다 | 큰 파일도 64MiB 디코딩 상한 안에서 동작하고 Ready 시간은 수백 ms 이하로 유지된다. CSV는 텍스트 파싱 비용이 더해진다 |
| 볼륨 해상도가 비용에 주는 영향은? | 16³→128³에서 `datasetUploadBytes` 65,536→33,554,432B, `dataset upload` 7.4→64.7ms, `upload CPU` 0.06→19.7ms, `volumeBytes` 69,632→33,558,528B다. 반면 `volumetricGpu` p50은 0.132~0.146ms로 변하지 않는다 | 데이터 업로드·메모리는 출력 볼륨 크기에 비례하고, 렌더링 비용은 고정 스텝 수에만 의존한다(6-B4와 일치) |
| 업로드 예산의 영향은? | 64³(4MiB) 업로드에서 예산 64KiB→16MiB일 때 `uploadFrames` 64→1, `datasetDeferred` 63→0, `ready` 1,137→27ms다. 활성 `upload CPU/GPU` 합은 약 11~10ms로 거의 일정하다 | 벽시계 업로드 시간은 예산 대기 때문에 늘어나지만 프레임은 계속 진행되고, 16MiB 기본 예산은 64³을 다음 프레임에 완료한다 |
| 로딩 중 프레임 정지가 있는가? | 64KiB 예산·64프레임 업로드 실행(warmup 0/80프레임)이 `status=ok`, fps 57.8(정상 60.9), `cpu` p50/p95 1.93/3.78ms, `gpu` p50/p95 1.28/1.36ms로 모든 프레임을 제시했다. stress 최대 로딩 프레임은 128³ 17.2ms, 256³ uint8 19.8ms(commit 1프레임)다 | 데이터 크기에 비례한 메인 스레드 정지는 없다. 업로드 commit 한 프레임에만 짧은 동기화가 있고 나머지 로딩 프레임은 정상 진행한다 |
| 대용량 데이터가 메모리 상한 안에 있는가? | 256³ uint8(16,777,216 voxel·디코딩 64MiB)이 `status=ok`, `peakDatasetCpuBytes=67,108,864`, `uploadBytes=524,288`(32³ 목표), `dropped=0`이다. 128³ 볼륨은 `volumeBytes=33,558,528`(32MiB+4KiB LUT)이다 | `DatasetLimits`(파일 64MiB·voxel 16M·디코딩 64MiB) 경계에서 동작한다 |
| 300프레임 뒤 자원이 기준 상태로 돌아오는가? | `--stress --data on`의 128³·256³ 실행 모두 `loadingFrames=7/18`, `pipelineCreations=0`, `baselineRestored=true`, `status=pass`다. Ready 후 `datasetCpuBytes=0`, `volumeBytes=528,384` 고정 | 업로드 후 CPU 데이터셋이 해제되고 300프레임 동안 데이터셋·볼륨 자원 드리프트가 없다 |
| 정확성·검증 | Debug 90/300 네 실행(128³ raw, 256³ uint8, 128³ 볼륨, 32³ CSV) 모두 `status=ok`, 검증 오류 0, 볼륨 샘플 검증 `matched=4 errors=0`다. 300프레임 stress도 검증 오류 0이다 | 대용량·예산 분할·CSV 경로 모두 검증 레이어에서 오류가 없고 LUT·볼륨 교체 검증이 통과한다 |
| 기본값 결정 | 데이터 업로드 예산 16MiB, 기본 `--volume-size 32`, `DatasetLimits`(파일 64MiB·디코딩 64MiB·voxel 16M) 유지 | 16MiB는 64³(4MiB)을 한 프레임에, 128³(32MiB)을 예산 대기로 3프레임에 완료한다. 기본 32³은 0.53MiB로 메모리 부담이 작다 |
| 6-C4 판정 | **완료** | 데이터 크기·포맷 스윕, 볼륨 해상도 스윕, 업로드 예산 스윕, 요청 반환·로딩 중 프레임 진행, 300프레임 stress, 기본값을 문서화했다 |

핵심 한 줄: **"요청 반환은 데이터 크기와 무관하게 0.005ms 이하이고, 64MiB 디코딩·16M voxel 데이터가 메모리 상한 안에서 Ready 130ms 이하로 동작하며, 업로드는 프레임 예산만큼 분할돼도 프레임이 계속 진행되고 300프레임 뒤 자원이 기준선으로 돌아온다."**

---

## 1. 환경과 방법

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 x86_64 (WSLg) |
| GPU | Microsoft Direct3D12 (NVIDIA GeForce RTX 4060) · dzn Vulkan 1.2.363 (비conformant) |
| 성능 빌드 | GCC C++20 RelWithDebInfo (`build/gcc-bench`, `NXT_BUILD_TESTS=OFF`) |
| 정확성 빌드 | GCC C++20 Debug (`build/gcc`), `VK_LAYER_KHRONOS_validation` 활성화 |
| 해상도 / swapchain | 1280x720 |
| present 요청 | `--present immediate` (WSLg dzn에서 Fifo로 폴백) |
| 성능 워밍업 / 측정 | 30 / 60 프레임 (`--scene demo`), 업로드 예산 스윕은 90 / 60 프레임 (`--scene mesh` + 삼각형 fixture) |
| 로딩 반응성 | 0 / 80 프레임 (64KiB 예산, 로딩이 측정 구간에 포함) |
| 정확성 워밍업 / 측정 | 90 / 300 프레임 (`--scene demo`) |
| 300프레임 수명 stress | `sandbox --stress --data on --data-path <file>` (frame-lifetime warmup 8 / frames 300) |
| 계측 필드 | `dataset.requestLatencyMs`, `requestToCpuReadyMs`, `readyMs`, `uploadMs`, `uploadCpuMs`, `uploadGpuMs`, `uploadFrames`, `assets.datasetDeferred/dropped`, `peak.datasetCpuBytes`, `peak.volumeMemoryBytes`, `volumetricGpuMs`, `cpuMs`, `gpuMs`, `memory` |
| 검증 | 모든 실행 `exit 0`, `status=ok`, 검증 레이어 `Validation Error`/VUID 0, 볼륨 검증 `errors=0` |

### 1.1 측정 지표

| 지표 | 정의 |
|---|---|
| `requestLatencyMs` | `Editor/Engine::requestDataset()` 동기 호출이 반환될 때까지의 wall 시간(ms)이다. 파일 I/O·파싱을 포함하지 않는다 |
| `requestToCpuReadyMs` | 요청 호출부터 CPU 파싱 완료(`CpuReady`)를 pump에서 관찰한 시점까지의 시간(ms)이다 |
| `readyMs` (`dataset ready`) | 요청 호출부터 GPU 업로드 완료(`Ready`)까지의 시간(ms)이다 |
| `uploadMs` (`dataset upload ms`) | 업로드 시작부터 완료까지의 wall 시간(ms)이다. 프레임 예산 대기 시간을 포함한다 |
| `uploadCpuMs` (`upload CPU`) | 업로드 중 CPU 매핑(`mapDatasetVolumeRange`)과 스테이징 memcpy 시간의 합(ms)이다 |
| `uploadGpuMs` (`upload GPU`) | 업로드 완료 프레임의 commit 구간(새 이미지 생성·GPU 복사·샘플링 검증 compute·`device.waitIdle`) wall 시간(ms)이다 |
| `uploadFrames` | 업로드가 진행된 프레임 수이다(완료 프레임 포함). 예산 대기 프레임도 센다 |
| `datasetDeferred` / `dropped` | 데이터셋 업로드가 프레임 예산 때문에 미뤄진 횟수 / 실패·드롭 횟수이다 |
| `peak.datasetCpuBytes` | CpuReady 시점에 관찰한 데이터셋 CPU 샘플 바이트 최댓값이다 |
| `peak.volumeMemoryBytes` | 실행 중 최대 볼륨 텍스처 + TF LUT GPU 바이트이다 |
| `volumetricGpuMs` (`volumetric ms`) | 레이 마칭 패스 GPU timestamp p50/p95(ms)이다(6-B4) |
| `cpuMs` / `gpuMs` | 프레임 CPU/GPU 시간 p50/p95(ms)이다 |

`uploadGpuMs`는 GPU timestamp가 아니라 commit 호출의 wall 시간이다. GPU 복사·검증과 `device.waitIdle()` 대기를 함께 포함하므로 순수 GPU 커널 시간보다 크고 WSLg dzn에서 6~18ms 변동이 있다. 상대 비교와 `uploadFrames`·`volumeBytes` 같은 결정적 값을 함께 본다.

### 1.2 측정 데이터

`tools/make_dataset_sweep.py`가 결정적 스윕 파일을 `build/gcc/dataset-sweep/`에 만든다. 저장소 fixture와 분리된 측정 전용 데이터이다.

| 파일 | 형식 | dims | scalar | 파일 바이트 | 디코딩 바이트 |
|---|---|---|---:|---:|---:|
| `sweep_8_raw.raw` | raw3 | 8×8×8 | float32 | 2,149 | 2,048 |
| `sweep_32_raw.raw` | raw3 | 32×32×32 | float32 | 131,176 | 131,072 |
| `sweep_64_raw.raw` | raw3 | 64×64×64 | float32 | 1,048,680 | 1,048,576 |
| `sweep_128_raw.raw` | raw3 | 128×128×128 | float32 | 8,388,715 | 8,388,608 |
| `sweep_256_uint8.raw` | raw3 | 256×256×256 | uint8 | 16,777,321 | 67,108,864 |
| `sweep_32_csv.csv` | csv | 32×32×32 | uint8 | 117,269 | 131,072 |

256³ uint8은 `DatasetLimits`의 최대 voxel 수(16,777,216)와 최대 디코딩 바이트(64MiB) 경계를 정확히 채운다.

---

## 2. 재현 명령

```bash
python3 tools/make_dataset_sweep.py --output build/gcc/dataset-sweep
BIN=build/gcc-bench/apps/sandbox/sandbox
DATA=build/gcc/dataset-sweep
COMMON="--benchmark --present immediate --warmup 30 --frames 60 --log-level info --scene demo --volumetric on"

# 데이터 크기·포맷 스윕 (volumeSize=32, upload budget 기본 16MiB)
for F in sweep_8_raw.raw sweep_32_raw.raw sweep_64_raw.raw sweep_128_raw.raw sweep_256_uint8.raw sweep_32_csv.csv; do
  $BIN $COMMON --data on --data-path $DATA/$F --report-json $DATA/reports/data_$F.json
done

# 볼륨 해상도 스윕 (64³ 데이터 고정, 기본 예산 16MiB)
for N in 16 32 64 128; do
  $BIN $COMMON --data on --data-path $DATA/sweep_64_raw.raw --volume-size $N \
    --report-json $DATA/reports/vol_$N.json
done

# 업로드 예산 스윕 (64³ 볼륨=4MiB, 64³ 데이터, 텍스처 없는 mesh 씬)
for B in 65536 262144 1048576 4194304 16777216; do
  $BIN --benchmark --present immediate --warmup 90 --frames 60 --log-level info \
    --scene mesh --mesh gltf/triangle_indexed.gltf --content tests/fixtures \
    --volumetric on --data on --data-path $DATA/sweep_64_raw.raw --volume-size 64 \
    --upload-bytes $B --report-json $DATA/reports/budget_$B.json
done

# 로딩 중 프레임 반응성 (64KiB 예산, 로딩이 측정 구간에 포함)
$BIN --benchmark --present immediate --warmup 0 --frames 80 --log-level info \
  --scene mesh --mesh gltf/triangle_indexed.gltf --content tests/fixtures \
  --volumetric on --data on --data-path $DATA/sweep_64_raw.raw --volume-size 64 \
  --upload-bytes 65536 --report-json $DATA/reports/loading_64k.json

# Debug + 검증 레이어 정확성 (90/300)
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --data on --data-path $DATA/sweep_128_raw.raw
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --data on --data-path $DATA/sweep_256_uint8.raw
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --data on --data-path $DATA/sweep_64_raw.raw --volume-size 128
build/gcc/apps/sandbox/sandbox --benchmark --present immediate --warmup 90 --frames 300 \
  --log-level info --scene demo --volumetric on --data on --data-path $DATA/sweep_32_csv.csv

# 300프레임 수명 stress (데이터셋 업로드 + 300프레임 기준선 복귀)
build/gcc/apps/sandbox/sandbox --stress --data on --data-path $DATA/sweep_128_raw.raw --log-level info
build/gcc/apps/sandbox/sandbox --stress --data on --data-path $DATA/sweep_256_uint8.raw --log-level info
```

---

## 3. 성능 결과 (RelWithDebInfo, 1280x720)

### 3.1 데이터 크기·포맷 스윕 (`--scene demo`, volumeSize=32, 기본 예산 16MiB)

| 데이터 | 파일 B | 디코딩 B | requestLatency ms | requestToCpuReady ms | ready ms | upload ms | upload CPU ms | upload GPU ms | uploadFrames | deferred / dropped | peak dataset CPU B | volGpu p50 ms | gpu frame p50 ms | cpu frame p50 ms | fps |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| raw3 8³ f32 | 2,149 | 2,048 | 0.004 | 78.5 | 92.0 | 13.5 | 0.32 | 13.1 | 1 | 0 / 0 | 2,048 | 0.173 | 0.634 | 2.265 | 61.0 |
| raw3 32³ f32 | 131,176 | 131,072 | 0.004 | 94.6 | 101.3 | 6.8 | 0.31 | 6.4 | 1 | 0 / 0 | 131,072 | 0.150 | 0.607 | 2.070 | 61.1 |
| raw3 64³ f32 | 1,048,680 | 1,048,576 | 0.005 | 62.3 | 81.2 | 18.9 | 0.82 | 18.1 | 1 | 0 / 0 | 1,048,576 | 0.141 | 0.603 | 2.272 | 61.2 |
| raw3 128³ f32 | 8,388,715 | 8,388,608 | 0.005 | 96.9 | 104.8 | 7.8 | 0.33 | 7.5 | 1 | 0 / 0 | 8,388,608 | 0.145 | 0.606 | 2.207 | 61.2 |
| raw3 256³ u8 | 16,777,321 | 67,108,864 | 0.005 | 112.6 | 129.2 | 16.7 | 0.36 | 16.3 | 1 | 0 / 0 | 67,108,864 | 0.246 | 0.705 | 2.208 | 61.2 |
| csv 32³ u8 | 117,269 | 131,072 | 0.005 | 116.4 | 132.4 | 16.0 | 2.50 | 13.5 | 1 | 0 / 0 | 131,072 | 0.203 | 0.656 | 2.052 | 61.2 |

- `requestLatency`는 모든 크기·포맷에서 0.004~0.005ms로 일정하다. 파일 크기 16MiB·디코딩 64MiB에서도 메인 스레드 요청 반환은 즉시 끝난다.
- 256³ uint8의 `peakDatasetCpuBytes`는 67,108,864B(64MiB)로 상한과 정확히 같고 `dropped=0`, `status=ok`다. 32³ 목표 볼륨 업로드는 524,288B로 데이터 원본 크기와 무관하다.
- `ready`는 81~132ms 범위다. 작은 파일의 60~90ms는 첫 pump 전 워밍업·프레임 준비 지연이 포함되고, 64MiB 디코딩에서도 129ms 이내다. CSV 32³은 파일은 raw 32³과 비슷하지만 텍스트 파싱 때문에 `requestToCpuReady`가 94.6→116.4ms로 늘어난다.
- 256³ uint8 실행의 `volGpu` p50은 0.246ms로 32³ f32의 0.145ms보다 다소 크다. 목표 볼륨 해상도는 32³으로 같으므로 TF·샘플 값 차이와 dzn 잡음 범위다.
- `upload GPU`는 같은 32³ 업로드에서도 6.4~18.1ms로 변동한다. commit의 `device.waitIdle()`·복사·검증 wall 시간이며 WSLg dzn 스케줄링 잡음이다. `uploadFrames=1`, `deferred=0`은 결정적이다.

### 3.2 볼륨 해상도 스윕 (`64³ raw3 f32` 데이터, 기본 예산 16MiB)

| volumeSize | volumeBytes | datasetUploadBytes | upload ms | upload CPU ms | upload GPU ms | uploadFrames | deferred | peak dataset CPU B | volGpu p50/p95 ms | gpu frame p50/p95 ms | cpu frame p50/p95 ms | fps |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 16 | 69,632 | 65,536 | 7.4 | 0.06 | 7.3 | 1 | 0 | 1,048,576 | 0.146 / 0.151 | 0.607 / 0.613 | 1.840 / 2.371 | 61.4 |
| 32 (기본) | 528,384 | 524,288 | 16.8 | 0.32 | 16.4 | 1 | 0 | 1,048,576 | 0.141 / 0.145 | 0.601 / 0.611 | 2.202 / 2.443 | 61.4 |
| 64 | 4,198,400 | 4,194,304 | 17.2 | 2.88 | 14.3 | 1 | 0 | 1,048,576 | 0.132 / 0.133 | 0.595 / 0.601 | 2.182 / 2.534 | 61.0 |
| 128 | 33,558,528 | 33,554,432 | 64.7 | 19.68 | 10.2 | 3 | 2 | 1,048,576 | 0.138 / 0.143 | 0.596 / 0.604 | 1.953 / 2.185 | 61.0 |

- `volumeBytes`는 `volumeSize³ × 16 + 4,096`(6-C3 단일 행 LUT)이다. 16³ 69,632B에서 128³ 33,558,528B로 512배 커진다.
- 업로드 바이트가 65,536→33,554,432B(512배)로 커지며 `upload CPU`는 0.06→19.7ms로 증가한다. 128³은 16MiB 예산으로 32MiB를 올려야 해서 첫 프레임 업로드가 지연되고 3프레임(대기 2회)에 완료된다.
- `volGpu` p50은 0.132~0.146ms로 해상도와 무관하다. 6-B4의 "스텝 수=비용, 해상도=메모리·품질" 결론이 실제 데이터 경로에서도 유지된다.

### 3.3 업로드 예산 스윕 (`--scene mesh` + 삼각형 fixture, 64³ 볼륨=4MiB, `64³ raw3 f32` 데이터)

텍스처가 큰 기본 데모에서는 단일 텍스처 staging 상한과 예산 비교가 섞이므로, 업로드 예산만 비교하기 위해 텍스처가 없는 mesh fixture 씬을 쓴다(삼각형 메시 1개).

| `--upload-bytes` | uploadFrames | datasetDeferred | dropped | ready ms | upload ms | upload CPU ms | upload GPU ms | volGpu p50/p95 ms | gpu frame p50/p95 ms | cpu frame p50/p95 ms | fps |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 65,536 (64KiB) | 64 | 63 | 0 | 1,137.4 | 1,119.2 | 2.92 | 8.68 | 0.280 / 0.302 | 1.523 / 1.666 | 1.897 / 2.320 | 60.9 |
| 262,144 (256KiB) | 16 | 15 | 0 | 355.7 | 337.5 | 2.78 | 8.51 | 0.240 / 0.304 | 1.074 / 2.084 | 1.651 / 2.166 | 60.6 |
| 1,048,576 (1MiB) | 4 | 3 | 0 | 158.0 | 139.3 | 2.43 | 7.78 | 0.360 / 0.391 | 1.712 / 1.900 | 1.840 / 2.153 | 61.1 |
| 4,194,304 (4MiB) | 1 | 0 | 0 | 28.5 | 9.5 | 2.47 | 6.98 | 0.405 / 0.437 | 1.859 / 2.034 | 1.995 / 2.258 | 61.1 |
| 16,777,216 (기본) | 1 | 0 | 0 | 27.3 | 9.4 | 2.42 | 6.92 | 0.425 / 0.461 | 1.934 / 2.041 | 2.003 / 2.245 | 61.1 |

- 예산이 4MiB(한 번에 올리는 크기) 이상이면 1프레임에 완료된다. 64KiB 예산에서는 64프레임에 걸쳐 `datasetDeferred=63`이지만 `dropped=0`이고, 매 프레임 `upload CPU` 조각으로 진행한다.
- wall `upload`는 예산 대기 때문에 9.4→1,119ms로 늘어나지만 활성 `upload CPU+GPU` 합은 약 10~11ms로 거의 일정하다. 업로드 예산은 한 프레임의 작업량을 제한하는 장치이고 총 작업량을 줄이지 않는다.
- 업로드 중에도 프레임은 계속 제시된다. 아래 3.4에서 로딩이 측정 구간에 포함된 실행을 따로 확인한다.

### 3.4 로딩 중 프레임 반응성

64KiB 예산으로 64³ 볼륨(4MiB)을 64프레임에 걸쳐 올리는 실행이다. 정상(steady) 값은 3.3의 64KiB 행(워밍업 90 뒤 측정)이다.

| 구간 | frames | uploadFrames | fps | cpu frame p50/p95 ms | gpu frame p50/p95 ms | volGpu p50/p95 ms |
|---|---:|---:|---:|---:|---:|---:|
| 로딩 중 (warmup 0 / 80프레임) | 80 | 64 | 57.8 | 1.928 / 3.778 | 1.281 / 1.362 | 0.935 / 1.007 |
| 정상 (warmup 90 / 60프레임) | 60 | 0 | 60.9 | 1.897 / 2.320 | 1.523 / 1.666 | 0.280 / 0.302 |

- 로딩 구간에서도 80프레임 모두 제시됐고 `status=ok`, `dataset.state=ready`다. fps는 57.8로 정상 60.9의 약 95%다.
- 로딩 중 cpu p95가 3.78ms로 정상 2.32ms보다 다소 높다. 업로드 조각 매핑과 완료 프레임 commit이 포함되지만 프레임이 멈추지는 않는다. gpu p50은 오히려 낮은데 warmup 0 첫 프레임 파이프라인·IBL 초기화 구간과 dzn 스케줄링 차이다.
- stress의 단일 최대 로딩 프레임은 128³ raw에서 17.2ms, 256³ uint8에서 19.8ms였다(업로드 commit 1프레임). 데이터 크기가 8배 커져도 최대 프레임은 2.6ms만 늘어 파일 크기에 비례하는 정지가 아니다.

---

## 4. 정확성·검증 결과 (Debug + validation, 90/300)

| 실행 | status | gpu frame p50/p95 ms | cpu frame p50/p95 ms | volGpu p50 ms | fps | dataset ready ms | upload ms | upload CPU/GPU ms | uploadFrames | peak dataset CPU B | peak volume B | 볼륨 검증 | 검증 오류 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|---:|
| 128³ raw3 f32 (32³ 목표) | ok | 3.634 / 5.785 | 2.955 / 3.230 | 0.830 | 61.1 | 193.0 | 8.4 | 0.62 / 7.69 | 1 | 8,388,608 | 528,384 | matched=4/4 | 0 |
| 256³ uint8 (32³ 목표) | ok | 3.873 / 6.045 | 2.766 / 3.138 | 1.240 | 60.9 | 349.5 | 8.3 | 0.58 / 7.68 | 1 | 67,108,864 | 528,384 | matched=4/4 | 0 |
| 64³ raw3 f32 (128³ 목표) | ok | 3.634 / 5.807 | 2.900 / 3.201 | 0.834 | 60.9 | 242.7 | 96.6 | 36.59 / 12.17 | 3 | 1,048,576 | 33,558,528 | matched=4/4 | 0 |
| 32³ CSV uint8 (32³ 목표) | ok | 3.615 / 5.556 | 2.760 / 3.185 | 1.011 | 61.0 | 123.3 | 7.0 | 0.56 / 6.39 | 1 | 131,072 | 528,384 | matched=4/4 | 0 |

네 실행 모두 `frames=300`, `warmup=90`, `asset` 실패 0, `dropped=0`, `Validation Error`/VUID 0건이다. 256³ uint8은 디코딩 64MiB 상한과 voxel 16M 상한을 정확히 채우고도 `status=ok`로 완료됐다.

### 4.1 300프레임 데이터셋 수명 stress

```text
stress: frame-baseline render(... volume=528384B)
stress: dataset ready loadingFrames=7 requestLatency=0.042ms ready=108.423ms upload=10.046ms uploadCpu=2.593ms uploadGpu=7.375ms uploadFrames=1 maxLoadingFrame=17.203ms datasetCpuBytes=0 volumeBytes=528384
stress: frame-lifetime warmup=8 frames=300 datasetLoadingFrames=7 pipelineCreations=0 baselineRestored=true
stress: result status=pass

stress: dataset ready loadingFrames=18 requestLatency=0.049ms ready=285.606ms upload=9.798ms uploadCpu=2.292ms uploadGpu=7.420ms uploadFrames=1 maxLoadingFrame=19.828ms datasetCpuBytes=0 volumeBytes=528384
stress: frame-lifetime warmup=8 frames=300 datasetLoadingFrames=18 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

- 첫 번째는 128³ raw(8MiB), 두 번째는 256³ uint8(디코딩 64MiB)이다.
- Ready 직후 `datasetCpuBytes=0`(CPU 샘플 해제), `volumeBytes=528,384`(32³ 볼륨 524,288 + TF LUT 4,096)로 기준선과 같다. 300프레임 동안 pipeline 생성 0, 자원 드리프트 0이다.
- stress의 전환 stress 구간에 나오는 asset `ERROR` 로그는 손상 씬 fixture의 의도된 실패이며 검증 레이어 오류가 아니다.

---

## 5. 기본값 결정

| 항목 | 값 | 근거 |
|---|---|---|
| 데이터 업로드 예산(`--upload-bytes`) | 16MiB (기본 유지) | 64³(4MiB)은 1프레임, 128³(32MiB)은 대기 포함 3프레임에 완료한다. 16MiB에서 64MiB 디코딩·128³ 볼륨도 `dropped=0`이고 프레임 진행이 유지된다. 더 작은 예산은 대기 프레임만 늘고 활성 작업량은 같다 |
| 기본 `--volume-size` | 32 (6-B4 유지) | 32³은 528,384B(0.50MiB)로 메모리 부담이 작고, 해상도는 `volGpu` 비용에 영향을 주지 않는다. 64³·128³은 4.0MiB·32.0MiB로 데이터 업로드 시간이 늘어나므로 필요할 때 선택한다 |
| `DatasetLimits` | 파일 64MiB, 축 1024, voxel 16,777,216, 디코딩 64MiB (6-C1 유지) | 최대 voxel·64MiB 디코딩 경계(256³ uint8)가 `status=ok`, `peakDatasetCpuBytes=64MiB`, `dropped=0`으로 동작해 상한을 낮출 근거가 없다 |
| 요청 반환 | worker 제출만 수행(기본 유지) | 데이터 크기 2KiB→16MiB에서 `requestLatency` 0.004~0.005ms로 일정하다 |
| `--stress --data` | 허용 | 데이터셋을 포함한 300프레임 기준선 복귀와 로딩 중 프레임 진행을 한 명령으로 검증한다 |

---

## 6. 주의사항

- 측정은 WSLg dzn RelWithDebInfo, 1280x720, 30/60 프레임 기준이다. CPU/GPU 절대 시간보다 같은 세션의 상대 비교로 판단한다. Debug 90/300 값은 검증용이라 절대 성능 기준이 아니다.
- `uploadGpuMs`는 GPU timestamp가 아니라 `commitUpload()` wall 시간이며 GPU 복사·샘플링 검증 compute·`device.waitIdle()` 대기를 포함한다. WSLg dzn에서 6~18ms 변동이 있으므로 `uploadFrames`·`datasetUploadBytes`·`volumeBytes` 같은 결정적 값과 함께 본다.
- 6-C4에서 런타임 업로드 검증 compute 파이프라인·descriptor·출력 버퍼를 `VolumeTexture` 생성 시 1회 만들어 재사용하도록 보완했다. 이전에는 업로드마다 파이프라인을 새로 만들어 commit wall 시간이 18~25ms 더 걸렸다.
- `readyMs`에는 첫 프레임 pump까지의 대기(작은 파일에서 60~80ms)가 포함된다. 파일 I/O·파싱 자체 시간은 `requestToCpuReadyMs`와 `requestLatencyMs`를 함께 본다.
- `peakDatasetCpuBytes`는 CpuReady 시점에 관찰한 디코딩된 `float32` 샘플 바이트이다. 파싱 중 파일 버퍼는 `DatasetLimits.maxFileBytes`(64MiB)로 제한되지만 별도 피크로 기록하지 않는다.
- stress의 전환·종료 주입 구간은 데이터셋을 요청하지 않고 frame-lifetime 구간만 `--data-path`를 사용한다. `--stress`는 여전히 `--benchmark`·`--scene`·`--mesh` 등 월드 선택 옵션과 함께 쓸 수 없다.
- 업로드 예산 스윕은 텍스처 staging 상한과 섞이지 않도록 텍스처 없는 mesh fixture 씬에서 측정했다. 기본 데모 씬에서 `--upload-bytes`를 작게 주면 기존 2-B4/6-C1 계약대로 단일 텍스처 staging이 예산을 넘어 텍스처가 드롭된다.
- `volumeBytes`는 6-C3의 단일 행 TF LUT(4,096B)를 포함한 정적 계산 값이며 실제 드라이버 할당 크기와 다를 수 있다.
