# Phase 5 5-D6 — 유지보수 게이트

> 측정일: 2026-12-30 · 로드맵 [phase5.md](../../roadmap/phase5.md) 5-D6의 결과물이다.
> Phase 5에서 늘어난 bindless·간접·GPU 컬링/다중 간접·비동기·후처리 경로의 부채를 점검하고 Phase 6으로 인계한다.

---

## 0. 한눈에 본 결과

| 질문 | 결과 | 판정 |
|---|---|---|
| ASan/UBSan 오류가 없는가? | `gcc-asan` default **620/620**, stress **61/61** 통과, AddressSanitizer/UBSan 보고 0 | 통과 |
| TSan stress가 통과하는가? | `gcc-tsan` stress **61/61** 통과, ThreadSanitizer 경고 0 | 통과 |
| 300프레임 수명 stress가 통과하는가? | 기본 조합·`--gpu-cull on --multi-indirect on --async-compute on` 모두 `baselineRestored=true`, `pipelineCreations=0` | 통과 |
| Phase 5 자원이 기준선으로 돌아오는가? | bindless(allocations=2 reallocations=0 memory=33408B), IBL 6,387,712B, 후처리 25,804,800B, GPU cull/multi 36버퍼·190,840,896B가 300프레임 동안 고정 | 통과 |
| 기능 탐지와 실제 경로가 일치하는가? | `--feature-report` support/fallback과 시작 로그·Engine/Renderer 폴백이 같은 `DeviceFeatures` helper를 사용하고 `multiIndirect` 항목까지 일치 | 통과 |
| 벤치마크 회귀가 임계값 이내인가? | 5-D5 기본 demo 대비 3회 중앙값 cpu/gpu p50/p95 변화가 모두 ±5% 이내(임계값 ±10%) | 통과 |
| 구조·경계 부채 | 800줄 초과 파일 6개와 80줄 초과 함수를 부채 등록부에 기록, Vulkan/vk:: 누수 0, 경고 0, `git diff --check` 통과 | 조건부(부채 기록) |
| **5-D6 게이트** | **통과 — Phase 6 착수 가능** | |

---

## 1. 검증 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 x86_64 (WSLg) |
| GPU | Microsoft Direct3D12 (NVIDIA GeForce RTX 4060) · dzn Vulkan 1.2.363 (비conformant) |
| 성능 빌드 | GCC C++20 RelWithDebInfo (`build/gcc-bench`, `NXT_BUILD_TESTS=OFF`) |
| 정확성 빌드 | GCC C++20 Debug (`build/gcc`), `gcc-asan`, `gcc-tsan` |
| 검증 레이어 | Debug 실행에서 `VK_LAYER_KHRONOS_validation` 활성화 |
| 해상도 / swapchain | 1280x720 |
| present | `--present immediate` 요청, WSLg dzn에서 Fifo 폴백 |
| 기본 씬 | `--scene demo`, 30/60 프레임(기본 demo) 및 Phase 4 등가 비교 |

---

## 2. Sanitizer / TSan

### 2.1 ASan/UBSan

```bash
cmake --build build/gcc-asan -j 7
ctest --test-dir build/gcc-asan -L default --output-on-failure
ctest --test-dir build/gcc-asan -L stress --output-on-failure
```

- `default`: **620/620 통과**
- `stress`: **61/61 통과**
- AddressSanitizer/UndefinedBehaviorSanitizer 보고 0
- `nxt_renderer_stress_tests`에 `compute_queue_test.cpp`, `upload_queue_test.cpp`, `indirect_buffer_test.cpp`를 추가해 그래픽스/compute 큐 계약과 간접 자원 계약을 stress 라벨에 포함했다.

### 2.2 TSan

```bash
bash tools/linux/tsan_test_runner.sh cmake --build build/gcc-tsan -j 7
bash tools/linux/tsan_test_runner.sh ctest --test-dir build/gcc-tsan -L stress --output-on-failure
```

- `stress`: **61/61 통과**
- ThreadSanitizer 경고·데이터 레이스 보고 0
- WSL2 TSan은 `setarch -R`로 ASLR을 끈 상태에서 실행해야 한다. 빌드 시 test discovery가 TSan 실행 파일을 직접 띄우므로 빌드와 ctest 모두 `tsan_test_runner.sh`로 실행했다.

---

## 3. 300프레임 수명 stress

```bash
./build/gcc/apps/sandbox/sandbox --stress --transitions 100 --log-level info
./build/gcc/apps/sandbox/sandbox --stress --transitions 100 \
  --gpu-cull on --multi-indirect on --async-compute on --log-level info
```

기본 조합 로그:

```text
stress: transitions=100 corrupt=25 interrupted=14 baselineRestored=true
stress: frame-baseline render(transient=25804800B descriptors=1072 pipelines=12 creates=0 shadow=2048px=33554432B
  instances(buffers=16 bytes=35840 allocations=20) indirect(buffers=0 bytes=0 allocations=0)
  bindless(allocations=2 reallocations=0 memory=33408B) ibl=6387712B postprocess=25804800B)
stress: frame-lifetime warmup=8 frames=300 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

GPU 컬링/다중 간접 조합 로그:

```text
stress: transitions=100 corrupt=25 interrupted=14 baselineRestored=true
stress: frame-baseline render(transient=25804800B descriptors=1072 pipelines=12 creates=0 shadow=2048px=33554432B
  instances(buffers=16 bytes=20480 allocations=16) indirect(buffers=36 bytes=190840896 allocations=36)
  bindless(allocations=2 reallocations=0 memory=33408B) ibl=6387712B postprocess=25804800B)
stress: frame-lifetime warmup=8 frames=300 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

- `ResourceSnapshot`과 `sameFrameResources()`가 transient·descriptor·pipeline·shadow·instance·indirect뿐 아니라 bindless 할당/재할당/메모리, IBL 바이트, 후처리 transient 바이트까지 300프레임 동안 비교한다.
- 두 조합 모두 검증 레이어 오류 0이며 `[ERROR]` 로그는 손상 fixture의 의도된 로드 실패뿐이다.
- GPU 컬링/다중 간접 조합에서 36개 슬롯 버퍼(190,840,896B, 182.0MiB)와 bindless·IBL·후처리 메모리가 프레임 중 늘지 않았다.

---

## 4. 기능 탐지와 실제 실행 경로

`build/gcc/apps/sandbox/sandbox --feature-report`와 Debug 시작 로그를 대조했다.

| 기능 | 지원 판정 (`DeviceFeatures`) | `support` | 폴백 키 | 실제 경로 |
|---|---|---|---|---|
| bindless | `descriptorIndexing` | true | `per-object-descriptor` | dzn에서 bindless 활성 |
| indirect | `drawIndirect` | true | `per-object-draw` | 간접 draw 경로 사용 가능 |
| GPU culling | `supportsGpuCull()` = `drawIndirect && drawIndirectCount` | true | `per-object-cull` | `--gpu-cull on` + cull 셰이더로 활성 |
| 다중 간접 draw | `supportsMultiIndirect()` = `supportsGpuCull() && shaderDrawParameters` | true | `single-indirect` | `--multi-indirect on` + indirect 셰이더로 활성 |
| timestamp | `timestamp` | true | `cpu-timer` | GPU timestamp 사용 |
| async compute | `dedicatedComputeQueueFamily` | true | `graphics-queue` | compute family 1 선택 |
| transfer queue | `dedicatedTransferQueueFamily` | false | `graphics-queue` | dzn에 전용 family 없어 그래픽스 큐 폴백 |

- `describeDeviceFeatures`, `--feature-report`, Engine 폴백, Renderer 경로 선택이 `supportsGpuCull()`/`supportsMultiIndirect()`를 공용으로 사용한다.
- 문서(`docs/design/02-components/rhi.md` §9)의 지원 표에 `drawIndirectCount`, `shaderDrawParameters`, `multiIndirect` 항목을 맞췄다.
- dzn에서는 transfer queue가 미지원으로 판정되고 실제 시작 로그에도 폴백 경고가 남는다.

---

## 5. 벤치마크 회귀

성능 판정은 `build/gcc-bench` RelWithDebInfo에서 같은 빌드·환경으로 수행했다.

### 5.1 5-D5 기준선 대비 (기본 demo, 3회 중앙값)

| 지표 | 5-D5 기준선 | 5-D6 현재(3회 중앙값) | 변화 |
|---|---:|---:|---:|
| cpu p50 | 2.040ms | 1.962ms | -3.8% |
| cpu p95 | 2.438ms | 2.329ms | -4.5% |
| gpu p50 | 0.452ms | 0.451ms | -0.2% |
| gpu p95 | 0.460ms | 0.461ms | +0.2% |
| draws / graphPasses | 9 / 9 | 9 / 9 | 동일 |
| pipelineCreations | 0 | 0 | 동일 |

- 회귀 임계값 ±10% 이내이며, 5-D6 변경은 렌더링 경로를 바꾸지 않아 p50/p95가 반복 측정 변동 범위에 머물렀다.

### 5.2 Phase 4 등가 경로 회귀 (같은 빌드)

Phase 4 등가 조건(`--ibl off --postprocess off --skybox procedural --shadow off --instancing on`)과 Phase 5 기본 조건을 같은 빌드에서 비교했다. 환경(Phase 4 baseline은 Clang·Intel Arc, 현재는 GCC·NVIDIA RTX 4060 WSLg)이 달라 절대값은 이력 문서와 직접 비교하지 않고, 같은 빌드 안의 불변성과 비용 차이를 확인했다.

| 작업 | 조건 | draws | batches | pipelineCreates | cpu p50/p95 | gpu p50/p95 |
|---|---|---:|---:|---:|---:|---:|
| demo materials 8 | Phase 4 등가 | 8 | 8 | 0 | 3.935/4.260ms | 0.114/0.127ms |
| demo materials 8 | Phase 5 기본 | 8 | 8 | 0 | 2.849/3.163ms | 0.316/0.327ms |
| objects 100k, instancing off | Phase 4 등가 | 65,025 | 0 | 0 | 171.617/180.516ms | 3.200/6.437ms |
| objects 100k, instancing off | Phase 5 기본 | 65,025 | 0 | 0 | 180.063/221.742ms | 10.293/12.269ms |

- Phase 4 등가 조건에서 `draws`, `batches`, `pipelineCreates=0`이 유지됐고 Phase 5의 IBL·후처리 비용은 `postprocessGpu`·IBL 자원으로 분리 관찰된다.
- `instances 100k`의 instancing 지표는 5-A2에서 배치 키가 `baseColorFactor`를 포함하도록 바뀐 설계 차이로 Phase 4 baseline의 `batches=1`과 직접 비교하지 않는다.

---

## 6. 구조·경계·부채 등록부

### 6.1 점검 결과

- `src/`·`apps/`에서 `vk::`·`vulkan/` 직접 사용 0건 (`renderer`, `engine`, `sandbox`).
- 최종 focused 빌드(`renderer`, `engine`, `sandbox`, stress, ASan, TSan)에서 새 컴파일러 경고 없음.
- `git diff --check` 통과.
- 800줄 초과 파일: `src/nxt/renderer/renderer.cpp`(1326), `src/nxt/renderer/indirect/indirect_gpu_writer.cpp`(1202), `src/nxt/renderer/passes/scene_pass.cpp`(1197), `src/nxt/engine/engine.cpp`(887), `src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp`(876), `src/nxt/engine/engine.hpp`(840). 80줄 초과 함수와 함께 분리·해결 항목으로 등록한다.

> 후속 갱신: 위 800줄 초과 구현 파일 중 `renderer.cpp`, `indirect_gpu_writer.cpp`, `scene_pass.cpp`, `engine.cpp`, `vulkan_command_buffer.cpp`는 기능 변경 없는 분리 리팩터링으로 책임별 파일과 디렉토리로 나뉘었다. `engine.hpp`는 공개 선언·문서 헤더로 유지한다. 최신 파일 배치는 [01-code-map.md](../../design/01-code-map.md)를 따른다.

### 6.2 부채 등록부

| 항목 | 상태 | 다음 계획 |
|---|---|---|
| 800줄 초과 파일 6개(`renderer.cpp`, `indirect_gpu_writer.cpp`, `scene_pass.cpp`, `engine.cpp`, `vulkan_command_buffer.cpp`, `engine.hpp`) | 대부분 해소(후속 분리) / `engine.hpp` 유지 | 구현 5개 파일은 책임별로 분리 완료. `engine.hpp`는 공개 API 개편 시 재검토 |
| 80줄 초과 함수(`Renderer::record`, `RenderGraph::execute`, `FrameLoop::frame`, `Engine::Engine` 등) | 부채 | 책임 단위 helper 추출, 기능 변화 없이 별도 정리 |
| shadow pass per-object draw 기록 | 이월 부채 | Phase 6 이후 instanced/indirect shadow pass 후보 |
| 인스턴스 슬롯 16개 예약·`memcpy` 분리 계측 없음 | 이월 부채 | 5-C2 업로드 큐 측정으로 일부 완화, 슬롯 정책은 유지 |
| `instancesPerDraw` JSON 2자리 반올림 | 이월 부채 | 리포트 스키마 변경 시 수정 |
| dzn 전용 transfer queue 없음 | 환경 제약 | 실제 전용 transfer queue 환경에서 재검증 |
| clang-format 미적용 기존 코드 | 이월 부채 | 별도 포맷 정리 커밋, CI 변경 구간 검사 |
| FXAA/TAA 미구현 | Phase 6 후보 | bloom·tonemap 기준선 확보 후 검토 |
| device lost/OOM 복구 없음(fail-fast 유지) | 이월 부채 | 복구 정책 필요 시 별도 설계 |

---

## 7. Phase 6 인계 계약

- **Compute queue/framework 계약:** `QueueRole::Graphics/Compute/Transfer`와 `DeviceFeatures::hasDedicatedComputeQueue()` 폴백(`graphics-queue`)을 사용한다. compute 제출은 `SubmitDesc::computeWaitSemaphore`와 `AsyncComputeQueue` 슬롯 fence로 그래픽스 제출과 동기화하고, compute GPU 시간은 compute 전용 timestamp pool로 측정한다. 새 compute pass는 `RenderGraph`의 `PassDomain::Compute` 또는 graphics encoder의 render pass 밖 dispatch를 사용하고 `StorageRead`/`StorageWrite` 배리어를 명시한다.
- **볼류메트릭/pass 계약:** 볼류메트릭 패스는 `RenderGraph` transient 자원과 `Sampled`/`StorageWrite`/`ColorAttachment` usage를 사용한다. persistent 자원은 소유 pass가 생성·파괴하고, 프레임 중 layout은 그래프가 계획한다. 패스는 `FrameContext`의 카메라·환경·시간 정보만 받고 RHI/Vulkan 타입을 노출하지 않는다.
- **자원 수명/검증 계약:** persistent GPU 자원은 소유 pass가 `destroy()`로 해제하고 Renderer가 패스 파이프라인 이후에 정리한다. transient 자원은 `TransientPool`에서 꺼내고 `releaseAll()`로 반납하며, `ResourceSnapshot`/frame-lifetime stress가 300프레임 기준선 복귀와 `pipelineCreations=0`을 검증한다. 기능은 `DeviceFeatures` 판정→Engine 폴백 경고→Renderer 경로 선택→`--feature-report`/로그 순서로 같은 기준을 공유한다.
- **측정·리포트 계약:** `FrameSummary`/benchmark 로그/JSON에 `gpu`, `shadowGpu`, `iblGpu`, `postprocessGpu`, `compute`, `memory`(`iblBytes`, `postprocessBytes`, `indirectBufferBytes`, `bindlessMemoryBytes`)를 기록하고, 새 기능은 opt-in/on-off 비교 표와 `docs/benchmarks/phase5/` 문서를 남긴다.
