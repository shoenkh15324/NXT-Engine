# 01-code-map — 코드 탐색 지도

> 로드맵 서브스텝을 시작할 때 관련 소스·테스트·빠른 검증 명령을 찾는 진입점이다.
> 설계의 "왜"는 `01-overview/`, `02-components/`, `03-pipeline/`를 보고,
> 변경 이력과 완료 조건은 `docs/roadmap/phaseN.md`를 본다.

## 1. 빠른 탐색 순서

1. 아래 표에서 해당 영역의 주요 소스와 테스트 타깃을 확인한다.
2. `docs/roadmap/phaseN.md`에서 요청된 서브스텝의 계약과 완료 조건을 읽는다.
3. 직전 단계 커밋을 패턴으로 확인한다.

```bash
git log --oneline --grep "<단계 id>" -n 5
git show --stat <hash>
git show <hash> -- <핵심 파일>
```

예: 4-C3 작업이면 `git log --oneline --grep "4-C" -n 5`로 4-C2·4-C1 커밋을 찾고,
`git show --stat`과 핵심 파일 diff만 확인해 같은 파일·API·테스트 패턴을 재사용한다.

4. 필요한 파일만 한 번에 읽고, 수정 후에는 해당 모듈 검증 스크립트를 실행한다.

## 2. 모듈별 소스·테스트·검증

| 모듈 | 주요 소스 | 테스트 타깃 | 빠른 검증 |
|---|---|---|---|
| core / jobs | `src/nxt/core/` (`jobs/*`, `concurrency/*`, `event/*`, `memory/*`, `diagnostics/*`, `handle/*`, `time/*`) | `nxt_core_tests`, `nxt_core_stress_tests` (`tests/nxt/core/`) | `tools/linux/verify-module.sh core` (stress: `core-stress`) |
| math | `src/nxt/math/` | `nxt_math_tests` (`tests/nxt/math/`) | `tools/linux/verify-module.sh math` |
| platform | `src/nxt/platform/` (`window/*`, `input/*`, `filesystem/*`, `backends/*`) | `nxt_platform_tests` (`tests/nxt/platform/`) | `tools/linux/verify-module.sh platform` |
| graphics / RHI | `src/nxt/graphics/rhi/`, `src/nxt/graphics/backends/vulkan/` | `nxt_graphics_tests` (`tests/nxt/graphics/`) | `tools/linux/verify-module.sh graphics` |
| ui | `src/nxt/ui/` (`ui_types.hpp`, `ui_backend.hpp`, `backends/imgui/`), `src/nxt/renderer/passes/ui/` (`ui_pass.*`), `shaders/ui/` | `nxt_ui_tests` (`tests/nxt/ui/`) | `cmake --build build/gcc --target nxt_ui_tests` (UI 어댑터·패스 계약 테스트) |
| renderer | `src/nxt/renderer/` (루트 `renderer.*`·`renderer_desc.hpp`·`renderer_stats.hpp`, `frame/*`, `scene/*`, `upload/*`, `indirect/*`, `ibl/*`, `graph/*`, `passes/*`, `shadow/*`, `world/*`, `texture/*`, `mesh/*`, `camera/*`) | `nxt_renderer_tests`, `nxt_renderer_stress_tests` (`tests/nxt/renderer/`, 주요 테스트는 소스와 같은 하위 폴더) | `tools/linux/verify-module.sh renderer` (stress: `renderer-stress`) |
| engine | `src/nxt/engine/` (`engine.*`, `engine_input.cpp`, `asset_loader.*`, `material_registry.hpp`, `frame/*`, `features/*`, `benchmark/*`, `scene/*`) | `nxt_engine_tests`, `nxt_engine_stress_tests` (`tests/nxt/engine/`, 소스와 같은 하위 폴더) | `tools/linux/verify-module.sh engine` (stress: `engine-stress`) |
| bindless/indirect | `src/nxt/renderer/descriptor/` `bindless_heap.*`, `material_set.*` / `src/nxt/renderer/indirect/` `indirect_gpu_writer.*`, `indirect_path.*`, `indirect_buffer.*` | `nxt_renderer_tests` (indirect/descriptor 테스트) | `tools/linux/verify-module.sh renderer` |
| assets | `src/nxt/assets/` (`gltf/*`, `dataset/*` — 파서·상태·볼륨 매핑·DataParameter·참조, `loading/*`, `texture/*`, `image/*`, `ibl/*`, `types/*`) | `nxt_assets_tests` (`tests/nxt/assets/`) | `tools/linux/verify-module.sh assets` |
| sandbox / app | `apps/sandbox/`, `apps/common/` | `nxt_sandbox_tests` (`tests/nxt/sandbox/`) | `tools/linux/verify-module.sh sandbox` |
| shaders / content | `shaders/` (`scene/`, `scene/pertexture/`, `environment/`, `shadow/`, `compute/`, `ibl/`, `postprocess/`, `particle/`, `volumetric/`), `content/` | 관련 모듈 테스트 (`renderer`, `sandbox`) | `tools/linux/verify-module.sh renderer` 또는 `sandbox` |

검증 스크립트는 `cmake --preset gcc`로 구성된 `build/gcc`가 필요하다.
빌드 디렉터리가 없으면 `cmake --preset gcc`를 먼저 실행한다.

### 2.1 renderer 폴더 구조

`src/nxt/renderer/` 루트에는 공개 진입점(`renderer.hpp`, `renderer.cpp`, `renderer_desc.hpp`, `renderer_stats.hpp`)만 두고,
나머지는 책임별 하위 폴더로 나눈다.

| 경로 | 내용 |
|---|---|
| `frame/` | `frame_context.*` — 한 프레임 임시 상태 |
| `scene/` | `draw_list.*`, `batch_list.*` — 컬링 결과와 배치 목록 |
| `compute/` | `compute_queue.*` — compute 제출·세마포어·`compute ms` 타임스탬프 공통 경로 (5-C3) |
| `upload/` | `upload_queue.*`, `instance_upload.*` — 비동기 업로드 배치와 인스턴스 슬롯 링 |
| `indirect/` | `indirect_buffer.*`, `indirect_path.*`, `indirect_gpu_writer.*`·`indirect_gpu_writer_prepare.cpp`·`indirect_gpu_writer_verify.cpp`·`indirect_gpu_writer_internal.hpp` — 간접 draw 경로와 GPU writer의 준비·기록·검증 분리(5-C5 다중 간접 구간·오브젝트 레코드, 5-C6 32,768 소스 청크·슬롯 통계, 5-C5 GPU 컬링 부채 해소 64-lane workgroup 3단계 scan/compaction 포함) |
| `ibl/` | `ibl_probe.*` — persistent IBL 큐브맵·BRDF LUT 자원, set 5/스카이 set 0 descriptor, GPU IBL 생성 패스 기록 소유 (5-D1, 5-D3) |
| `passes/` | 도메인별 하위 폴더: `scene/`(`scene_pass.*`·`scene_pass_record.cpp`·`scene_pass_internal.hpp`·`scene_shader_contract.*`·`object_push_constants.hpp` — ScenePass 수명/선언과 draw 기록 분리), `environment/`(`environment_pass.*`), `shadow/`(`shadow_pass.*`), `particle/`(`particle_volume_pass.*`·`particle_volume_render_pass.*`), `volumetric/`(`volumetric_ray_march_pass.*`·`volume_transfer_function.*`·`transfer_function_model.*` — 정적 볼륨 레이 마칭 6-B2, 전송 함수 LUT 6-B3, tf·컬러맵 데이터 모델·프리셋·직렬화 6-C3), `postprocess/`(`post_process_pass.*`·`compute_pass.*`). 루트에는 공용 기반 `render_pass.hpp`·`frame_uniforms.*`와 offscreen 카피 `copy_pass.*`를 둔다 |
| `graph/` | `render_graph.*`, `transient_pool.*` — 일반 그래프 인프라, `renderer_graph.cpp` — Renderer의 프레임 그래프 구성·기록·통계 |
| `descriptor/` | `bindless_heap.*`, `material_set.*` |
| `mesh/`, `texture/`, `shadow/`, `camera/`, `world/` | 각 도메인 자원·계약 |

`tests/nxt/renderer/`도 테스트가 존재하는 도메인에 맞춰 `camera/`, `compute/`, `descriptor/`, `graph/`, `indirect/`, `mesh/`, `passes/`(소스 하위 폴더와 같은 `scene/`·`environment/`·`particle/`·`volumetric/`·`ui/`), `scene/`, `shadow/`, `texture/`, `upload/`로 나눈다.

### 2.2 engine 폴더 구조

`src/nxt/engine/` 루트에는 Engine 본체와 공개 서비스(`engine.*`, `engine_input.cpp`, `asset_loader.*`, `material_registry.hpp`)를 두고,
나머지는 책임별 하위 폴더로 나눈다.

| 경로 | 내용 |
|---|---|
| `frame/` | `frame_loop.*`, `frame_stats.*` — 프레임 제출·표시와 통계 |
| `features/` | `render_features.*`, `device_features.*` — 렌더 기능 설정과 장치 기능 판정 |
| `benchmark/` | `engine_benchmark.cpp`, `benchmark_log.*` — 벤치마크 실행과 리포트 포맷 |
| `scene/` | `scene.*`, `scene_proxy_bridge.*`, `light.hpp`, `material_snapshot.hpp` — 논리 씬과 렌더 프록시 변환 |

`tests/nxt/engine/`도 `benchmark/`, `features/`, `frame/`, `scene/`로 소스 구조를 따라 나눈다.

### 2.3 core/jobs 폴더 구조

`src/nxt/core/jobs/`는 13개 파일·약 1,000줄 규모의 단일 `jobs` 하위 시스템이다. `Job`/`JobCounter`,
`ThreadSource`/`StdThreadSource`, `Worker`/`WorkerPool`, `Scheduler`/`parallelFor`가 서로 강하게 연결되어 있어
1~2파일짜리 하위 디렉토리로 나누지 않고 평면 구조를 유지한다. 테스트는 `tests/nxt/core/jobs/`에 함께 모인다.


## 3. 로드맵 영역 → 우선 탐색 모듈

| 로드맵 | 주로 보는 모듈 | 관련 설계 문서 |
|---|---|---|
| Phase 0 (`0-A`~`0-D`) | core, platform, graphics/RHI, engine, renderer | `01-overview/architecture.md`, `02-components/rhi.md`, `platform.md`, `core.md` |
| Phase 1 (`1-A`~`1-D`) | core/jobs, platform, engine, sandbox | `02-components/jobs.md`, `core.md`, `engine.md` |
| Phase 2 (`2-A`~`2-D`) | assets, engine, renderer, sandbox | `02-components/assets.md`, `04-data-flow/*` |
| Phase 3 (`3-A`~`3-E`) | renderer (`camera/*`, `passes/*`), math, platform, engine | `02-components/renderer.md`, `math.md`, `platform.md` |
| Phase 4 (`4-A`~`4-D`) | renderer (`graph/*`, `passes/*`, `shadow/*`, `scene/batch_list.*`, `upload/instance_upload.*`, `world/*`, `texture/*`), engine (`material_registry.*`, `features/render_features.*`), shaders | `01-overview/architecture.md`, `02-components/renderer.md`, `03-pipeline/rendering.md`, `03-pipeline/render-graph.md`, `03-pipeline/passes/*`, `03-pipeline/batching-instancing.md` |
| Phase 5 (`5-A`~`5-D`) | renderer (`descriptor/bindless_heap.*`, `descriptor/material_set.*`, `indirect/indirect_buffer.*`, `indirect/indirect_path.*`, `indirect/indirect_gpu_writer.*`, `ibl/ibl_probe.*`, `upload/upload_queue.*`, `passes/scene/scene_pass.*`, `passes/frame_uniforms.*`, `renderer_desc.hpp`, `renderer_stats.hpp`), assets (`ibl/ibl_probe_data.*`), graphics/RHI (`core/device.hpp`, `core/device_features.hpp`, `frame/command_buffer.hpp`, `query.hpp`, `resource/descriptor.hpp`, `common/enums.hpp`), `backends/vulkan`, `shaders/`, sandbox (`feature_report.*`) | `02-components/renderer.md`, `02-components/assets.md`, `rhi.md`, `03-pipeline/passes/scene-pass.md`, `03-pipeline/passes/environment-pass.md`, `03-pipeline/async-asset-loading.md` |
| Phase 6 (`6-A`~`6-C`) | graphics/RHI, renderer (`passes/*`), assets (`dataset/*`, `types/cpu_dataset.hpp`), engine (`features/*`, `engine.*`, `asset_loader.*`, `benchmark/*`), sandbox | `02-components/renderer.md`, `02-components/assets.md`, `02-components/engine.md`, `assets/dataset-contract.md`, `data-parameters.md`, `async-asset-loading.md`, `rhi.md` |
| Phase 7 (`7-A`~`7-E`) | ui (`src/nxt/ui/*`), renderer (`passes/ui/*`), platform/input, engine (`scene/*`, `engine.*`, `features/*`), sandbox | `02-components/ui.md`, `03-pipeline/passes/ui-pass.md`, `decisions/0001-ui-library.md`, `platform.md`, `engine.md`, `renderer.md` |
| Phase 8 (`8-A`~`8-D`) | assets, graphics/RHI, renderer, engine | `02-components/assets.md`, `renderer.md`, `rhi.md` |

현재 물리 모듈은 아직 없다. Phase 7에서 새 모듈을 추가하면 이 표와 검증 스크립트를 함께 갱신한다.

## 4. 파이프라인 상세 문서 → 소스 연결

| 파이프라인 문서 | 주요 소스·셰이더 |
|---|---|
| `03-pipeline/render-graph.md` | `src/nxt/renderer/graph/renderer_graph.cpp` (`buildGraph`, `record`, `logGraphStats`), `src/nxt/renderer/graph/render_graph.*`, `transient_pool.*` |
| `03-pipeline/passes/scene-pass.md` | `src/nxt/renderer/passes/scene/scene_pass.*` (파이프라인·선언) / `passes/scene/scene_pass_record.cpp` (`recordPerObject`·`recordMultiDraw`·`recordInstanced`·`recordGpuCull`·`recordMultiIndirect`) / `passes/scene/scene_pass_internal.hpp`, `src/nxt/renderer/indirect/indirect_buffer.*`, `src/nxt/renderer/indirect/indirect_path.*`, `src/nxt/renderer/indirect/indirect_gpu_writer.*`·`indirect_gpu_writer_prepare.cpp`·`indirect_gpu_writer_verify.cpp`·`indirect_gpu_writer_internal.hpp`, `src/nxt/renderer/ibl/ibl_probe.*`, `src/nxt/renderer/graph/renderer_graph.cpp` (`record`), `src/nxt/renderer/renderer.cpp` (`makeScenePassResources`), `passes/frame_uniforms.*`, `passes/scene/object_push_constants.hpp`, `passes/scene/scene_shader_contract.*`, `descriptor/material_set.*`, `texture/texture_registry.*`, `texture/texture_upload.*`, `shaders/scene/scene.vert`, `shaders/scene/scene_instanced.vert`, `shaders/scene/scene.frag`, `shaders/scene/pertexture/scene_pertexture.*` |
| `03-pipeline/passes/shadow-pass.md` | `src/nxt/renderer/passes/shadow/shadow_pass.*`, `src/nxt/renderer/shadow/shadow_matrix.*`, `shadow_params.hpp`, `renderer.cpp` (`createShadowDescriptors`), `graph/renderer_graph.cpp` (그림자 행렬·프레임 파라미터), `shaders/shadow/shadow.vert`, `shaders/scene/scene.frag` |
| `03-pipeline/passes/environment-pass.md` | `src/nxt/renderer/passes/environment/environment_pass.*`, `src/nxt/renderer/ibl/ibl_probe.*`, `src/nxt/renderer/graph/renderer_graph.cpp` (sky/grid 패스 선언·부착물 layout), `shaders/environment/sky.vert`, `shaders/environment/sky.frag`, `shaders/environment/sky_cubemap.frag`, `shaders/environment/grid.vert`, `shaders/environment/grid.frag`, `engine_input.cpp` (`handleEnvironmentKeys`) |
| `03-pipeline/passes/copy-pass.md` | `src/nxt/renderer/passes/copy_pass.*`, `renderer_desc.hpp` (`offscreenColorFormatFor`), `src/nxt/renderer/graph/renderer_graph.cpp` (offscreen 경로·채널 스왑), `transient_pool.cpp`, `shaders/scene/scene.frag`, `shaders/environment/sky.frag`, `shaders/environment/grid.frag` |
| `03-pipeline/batching-instancing.md` | `src/nxt/renderer/scene/batch_list.*`, `src/nxt/renderer/upload/instance_upload.*`, `passes/scene/scene_pass_record.cpp` (`recordInstanced`, `recordMultiDraw`, `recordPerObject`), `src/nxt/graphics/rhi/frame/command_buffer.hpp` (`drawMulti`), `src/nxt/renderer/graph/renderer_graph.cpp` (upload/통계), `engine.cpp` (`recordFrame`의 `buildBatches`), `shaders/scene/scene_instanced.vert` |
| `03-pipeline/async-asset-loading.md` | `src/nxt/engine/asset_loader.*`, `src/nxt/assets/loading/async_asset_loader.*`, `asset_manager.hpp`, `events.hpp`, `src/nxt/assets/dataset/dataset_parser.*`, `src/nxt/assets/types/cpu_dataset.hpp`, `src/nxt/renderer/mesh/mesh_upload.*`, `src/nxt/renderer/texture/texture_upload.*`, `src/nxt/renderer/upload/upload_queue.*`, `src/nxt/engine/benchmark/benchmark_log.*`, `src/nxt/engine/engine.cpp` (`pumpFrame`, `unloadScene`, `switchScene`), `src/nxt/engine/frame/frame_loop.cpp` (`frame` 업로드 제출) |
| `03-pipeline/data-parameters.md` | `src/nxt/assets/dataset/dataset_service.*`, `data_parameter.*`, `dataset_reference.*`, `src/nxt/engine/engine.*` (`dataParameterProvider`, `setDataParameter`), `src/nxt/renderer/passes/volumetric/volumetric_ray_march_pass.*` (`setRayMarchSteps`), `apps/sandbox/options.*`, `benchmark_report.cpp` |
| `03-pipeline/passes/ui-pass.md` | `src/nxt/renderer/passes/ui/ui_pass.*`, `shaders/ui/ui.vert`, `shaders/ui/ui.frag`, `src/nxt/ui/*`, `src/nxt/renderer/graph/renderer_graph.cpp` (`declareUiPass`), `src/nxt/graphics/rhi/frame/command_buffer.hpp` (`setScissorRect`), `src/nxt/engine/engine.cpp` (`pumpFrame` UI 빌드·`recordFrame` `uiDrawData`) |
| `03-pipeline/passes/volumetric-pass.md` | `src/nxt/renderer/passes/volumetric/volumetric_ray_march_pass.*`, `volume_transfer_function.*`, `transfer_function_model.*`, `src/nxt/renderer/texture/volume_texture.*`, `shaders/volumetric/volume_ray_march.frag`, `src/nxt/assets/dataset/*`, `src/nxt/engine/asset_loader.*` |
| `03-pipeline/camera-and-input.md` | `src/nxt/platform/input/input_device.hpp`, `platform/backends/linux/wayland_input.cpp`, `platform/backends/windows/win32_window.cpp`, `src/nxt/renderer/camera/*`, `src/nxt/engine/engine.cpp` (`pumpFrame`, `recordFrame`), `src/nxt/engine/engine_input.cpp` (`handleFrameInput`, `handleEnvironmentKeys`), `apps/sandbox/camera_setup.cpp` |

## 5. 검증 스크립트

`tools/linux/verify-module.sh <module>`은 해당 모듈의 테스트 타깃만 빌드하고
해당 테스트 prefix만 실행한다.

| 인자 | CMake 타깃 | CTest 선택 |
|---|---|---|
| `core` / `core-stress` | `nxt_core_tests` / `nxt_core_stress_tests` | `^core::` / `^core_stress::` |
| `math` | `nxt_math_tests` | `^math::` |
| `platform` | `nxt_platform_tests` | `^platform::` |
| `graphics` | `nxt_graphics_tests` | `^graphics::` |
| `renderer` / `renderer-stress` | `nxt_renderer_tests` / `nxt_renderer_stress_tests` | `^renderer::` / `^renderer_stress::` |
| `engine` / `engine-stress` | `nxt_engine_tests` / `nxt_engine_stress_tests` | `^engine::` / `^engine_stress::` |
| `assets` | `nxt_assets_tests` | `^assets::` |
| `sandbox` | `nxt_sandbox_tests` | `^sandbox::` |

전체 빌드, sanitizer, 벤치마크 루프는 사용자가 요청하거나 해당 서브스텝의
완료 조건이 명시적으로 요구할 때만 실행한다.
