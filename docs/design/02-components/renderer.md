# Renderer 컴포넌트 설계

Renderer는 월드에 있는 오브젝트를 GPU로 그리는 역할을 맡습니다.
이 문서는 Phase 5까지 반영한 현재의 Renderer 구조를 초보자도 따라갈 수 있도록 설명합니다.
기능을 먼저 큰 그림으로 보고 싶다면 [NXT Engine 아키텍처](../01-overview/architecture.md)를 먼저 읽어도 좋습니다.

이 문서에서 자주 쓰는 말을 먼저 정리하면 다음과 같습니다.

- **패스(pass)** 는 한 번에 하는 그리기 단계입니다. 이 엔진에는 `ComputePass`, `ShadowPass`, `EnvironmentPass`의 sky/grid, `ScenePass`, `PostProcessPass`, `CopyPass`, `UiPass`가 있습니다.
- **렌더 그래프(RenderGraph)** 는 패스가 어떤 자원을 읽고 쓰는지 선언하면 실행 순서와 배리어를 정해 주는 장치입니다.
- **파이프라인(pipeline)** 은 셰이더와 깊이 테스트·블렌딩·정점 배치를 묶은 그리기 규칙입니다.
- **descriptor set** 은 셰이더가 텍스처와 uniform buffer를 찾도록 묶어 둔 주소록입니다.
- **push constant** 는 draw 직전에 셰이더로 바로 보내는 작은 값 묶음입니다.
- **transient 자원** 은 한 프레임 안에서만 쓰는 임시 이미지입니다.
- **배치(batch)** 는 메시·재질·파이프라인 상태가 같은 오브젝트 묶음이고, **인스턴싱(instancing)** 은 배치 하나를 draw 하나로 그리는 방법입니다.

더 많은 용어는 [용어 사전](../00-glossary.md)에 있습니다.
바인드리스/간접 드로우/GPU 컬링 아키텍처는 [bindless-indirect.md](bindless-indirect.md)에 자세히 설명되어 있습니다.

---

## 1. Renderer가 하는 일

Renderer는 화면에 무엇을 어떤 순서로 그릴지 정하고, 그 명령을 RHI의 `CommandEncoder`에 기록합니다.
Vulkan 타입과 호출은 Renderer가 아니라 `graphics` 계층의 Vulkan 백엔드가 담당합니다.

| 책임 | 설명 |
|---|---|
| **컬링** | 화면에 보이지 않는 오브젝트를 걸러 `DrawList`를 만듭니다. worker 스레드와 병렬로 처리할 수 있습니다. |
| **배칭과 인스턴스 업로드** | `instancing`이 켜져 있으면 `BatchList`를 만들고, 이번 프레임 인스턴스 데이터를 GPU 슬롯에 올립니다. |
| **렌더 그래프 구성** | compute·IBL 생성·shadow·sky·scene·grid·후처리(bloom/tonemap)·copy 패스를 선언하고, 패스 순서·배리어·transient 자원 수명을 그래프에 맡깁니다. |
| **씬 그리기** | `ScenePass`가 재질·조명·그림자를 적용해 메시와 단위 삼각형을 그립니다. |
| **그림자 패스** | `ShadowPass`가 방향광 시점에서 그림자 맵을 만듭니다. |
| **환경 패스** | `EnvironmentPass`가 절차적 하늘·cubemap 스카이박스와 기준면 그리드를 그립니다. |
| **IBL 환경 조명** | `IBLProbe`가 persistent IBL 큐브맵·BRDF LUT 자원과 set 5·cubemap sky set 0 descriptor, GPU IBL 생성 파이프라인을 소유합니다. 픽셀 데이터는 첫 프레임 그래프의 GPU IBL 패스가 1회 기록합니다 (5-D1, 5-D3). |
| **HDR 후처리** | `--postprocess on`이면 transient HDR `hdrScene`에 bloom 추출·blur·ACES tonemap을 적용해 swapchain에 출력합니다 (5-D4). 후처리 off이면 기존 `CopyPass`/직접 그리기 경로를 씁니다. |
| **offscreen 복사** | 후처리 off의 `multipass` 경로에서 transient offscreen 색을 swapchain 이미지로 복사합니다. |
| **UI 패스** | `--ui on`일 때 중립 `UiDrawData`를 알파 블렌딩·draw별 scissor로 최종 화면에 그립니다. UI 라이브러리 타입은 `nxt::ui` 백엔드 안에만 있습니다 (7-A0). |
| **메시 GPU 등록·해제** | `MeshRegistry`와 핸들로 GPU 메시 버퍼의 수명을 관리합니다. |
| **텍스처 GPU 등록·해제** | `TextureRegistry`와 핸들로 GPU 텍스처 image·view를 관리하고 bindless 텍스처 인덱스를 반환합니다. |
| **Sampler·descriptor 소유** | base color·IBL sampler, texture descriptor layout·pool, 그림자 descriptor layout·pool, IBL descriptor layout·pool을 소유합니다. |
| **통계 제공** | draw 수, 배치 수, descriptor 갱신 수, pipeline 수, transient·그림자·인스턴스 메모리, GPU 시간을 로그와 벤치마크 리포트로 넘깁니다. |

---

## 2. 한 프레임 전체 흐름

기본 설정 한 프레임은 다음과 같이 흐릅니다.

```mermaid
flowchart TD
    A["Engine::recordFrame"] --> B["카메라 view·projection·frustum 계산"]
    B --> C["Renderer::cull - DrawList 만들기"]
    C --> D{"instancing이 켜져 있나?"}
    D -->|"yes"| E["buildBatches - BatchList 만들기"]
    D -->|"no"| F["배치 없음"]
    E --> G["FrameContext 구성 - 환경, 조명, DrawList, BatchList"]
    F --> G
    G --> H["Renderer::record"]
    H --> H0["ComputePass / 첫 프레임 GPU IBL 생성 준비"]
    H0 --> H1["IndirectDrawPath::prepare · IndirectGpuWriter 준비"]
    H1 --> I["InstanceUploader::upload - 인스턴스 데이터를 프레임 슬롯에 복사"]
    I --> J["RenderGraph에 패스 선언 - compute/IBL/shadow/sky/scene/grid/후처리 또는 copy"]
    J --> K["ShadowPass - 그림자 맵에 깊이 기록"]
    K --> L["EnvironmentPass sky - 하늘 Clear 또는 cubemap"]
    L --> M["ScenePass - 경로 우선순위에 따라 오브젝트 그리기"]
    M --> N["EnvironmentPass grid - 기준면 그리기"]
    N --> O["PostProcessPass - HDR bloom·tonemap, 또는 후처리 off이면 CopyPass"]
    O --> P["FrameLoop submit -> present"]
```

패스는 기능 토글에 따라 일부만 선언됩니다.

| 토글 | 영향 |
|---|---|
| `--shadow on|off` | `off`면 `ShadowPass`를 선언하지 않고, 씬 셰이더는 그림자 샘플링을 건너뜁니다. |
| `--skybox procedural\|cubemap\|off` | 배경 하늘 방식을 고릅니다. 기본은 `cubemap`이며 `off`면 sky 패스를 선언하지 않고 씬 패스가 색을 Clear합니다. `--ibl off`로 cubemap을 쓸 수 없으면 `procedural`로 폴백합니다. |
| `--ibl on\|off` | 정적 환경 맵 기반 IBL을 켭니다. 기본은 `on`이고 `off`면 zero cubemap·zero BRDF LUT·최대 LOD 0을 바인딩해 IBL 기여를 없앱니다 (5-D1). |
| `--postprocess on\|off` | HDR bloom·tonemap 후처리를 켭니다. 기본은 `on`이며 `off`면 LDR offscreen + `CopyPass` 또는 직접 그리기 경로를 씁니다 (5-D4). |
| `--grid on|off` | `off`면 grid 패스를 선언하지 않습니다. |
| `--multipass on|off` | `off`면 swapchain 이미지에 직접 그리고 `CopyPass`를 쓰지 않습니다. |
| `--lighting on|off` | `off`면 직접광 색을 0으로 만들어 ambient만 남깁니다. |
| `--instancing on|off` | `off`면 배치 목록을 만들지 않고 오브젝트마다 draw를 기록합니다. |
| `--multidraw on|off` | `on`이면 컬링 목록의 연속된 같은 mesh·pipeline 구간을 RHI `drawMulti` 번들 하나로 기록합니다 (5-A3). |
| `--bindless on|off` | `off`이면 bindless 배열 대신 per-texture descriptor set과 96바이트 push constant를 쓰는 기존 경로로 비교합니다 (5-A4). |
| `--indirect on|off` | `on`이고 업로드가 성공하면 visible 오브젝트마다 `drawIndirect`/`drawIndexedIndirect` 한 번으로 기록합니다. 기본값은 `off`입니다 (5-B2). |
| `--gpu-cull on\|off` | GPU 프러스텀 컬링·compaction 경로를 켭니다. 기본값은 `off`입니다 (5-C4~C6). |
| `--multi-indirect on\|off` | 구간별 다중 간접 draw와 오브젝트 레코드 storage buffer를 사용합니다. 기본값은 `off`입니다 (5-C5). |
| `--async-compute on\|off` | 전용 compute 큐로 compute 패스를 제출합니다. 기본값은 `off`입니다 (5-C1/C2). |
| `--transfer-queue on\|off` | 전용 transfer 큐 업로드 경로를 사용합니다. 기본값은 `off`입니다 (5-C1/C2). |

기본 설정의 패스 순서는 `compute → iblIrradiance → iblPrefilter → iblBrdf → shadow → sky → scene → grid → bloomExtract → bloomBlurH → bloomBlurV → tonemap`입니다
(IBL 생성 패스는 첫 프레임에만 자원 생성 경로로 들어가고, 후처리 off이면 `copy`가 마지막 패스가 됩니다).
패스 순서 자체는 `Renderer::buildGraph()`가 선언하고, 실제 실행 순서와 배리어는 `RenderGraph::compile()`이 결정합니다.

---

## 3. 핵심 클래스와 파일

| 부품 | 파일 | 역할 |
|---|---|---|
| `Renderer` | `renderer.hpp`, `renderer.cpp`, `graph/renderer_graph.cpp` | `renderer.cpp`는 수명·자원·컬링을, `graph/renderer_graph.cpp`는 그래프 구성·패스 연결·프레임 기록·통계를 담당합니다. |
| `RendererDesc` / `offscreenColorFormatFor` | `renderer_desc.hpp` | 렌더러 생성 설정과 offscreen 색 형식 선택 규칙입니다. |
| `RendererGraphStats` | `renderer_stats.hpp` | `Renderer::GraphStats` 별칭이 가리키는 프레임 통계입니다. |
| `IndirectDrawPath` | `indirect/indirect_path.hpp`, `indirect_path.cpp` | 간접 인수 CPU 버퍼·GPU 업로더·제출 뷰와 간접 통계를 묶습니다 (5-B2). |
| `IndirectGpuWriter` | `indirect/indirect_gpu_writer.hpp`, `indirect_gpu_writer.cpp`·`prepare.cpp`·`verify.cpp` | GPU 컬링·다중 간접 슬롯과 compute dispatch, CPU 준비, 동기 검증을 담당합니다 (5-C4~C6). |
| `ComputePass` | `passes/postprocess/compute_pass.hpp`, `compute_pass.cpp` | 프레임 슬롯별 후처리 gain 이미지를 compute로 생성합니다 (5-C3). |
| `PostProcessPass` | `passes/postprocess/post_process_pass.hpp`, `post_process_pass.cpp` | HDR bloom 추출·blur·ACES tonemap 패스와 파이프라인을 소유합니다 (5-D4). |
| `RenderGraph` | `graph/render_graph.hpp`, `graph/render_graph.cpp` | 패스 읽기·쓰기 선언, 의존성 컴파일, 배리어 계획, transient 수명 계산을 합니다. |
| `TransientPool` | `graph/transient_pool.hpp`, `graph/transient_pool.cpp` | 형식·크기·용도가 같은 transient 이미지를 재사용합니다. |
| `ScenePass` | `passes/scene/scene_pass.hpp`, `passes/scene/scene_pass.cpp`, `passes/scene/scene_pass_record.cpp`, `passes/scene/scene_pass_internal.hpp` | `scene_pass.cpp`는 수명·파이프라인·그래프 선언을, `scene_pass_record.cpp`는 GPU cull·다중 간접·간접·다중 드로우·인스턴스·일반 draw 기록을 담당합니다. |
| `EnvironmentPass` | `passes/environment/environment_pass.hpp`, `passes/environment/environment_pass.cpp` | 절차적 하늘·cubemap 스카이박스와 그리드를 그립니다. |
| `IBLProbe` | `ibl/ibl_probe.hpp`, `ibl/ibl_probe.cpp` | persistent IBL 큐브맵·BRDF LUT 자원, set 5·스카이 set 0, GPU IBL 생성 파이프라인을 소유합니다 (5-D1, 5-D3). |
| `ShadowPass` | `passes/shadow/shadow_pass.hpp`, `passes/shadow/shadow_pass.cpp` | 빛 시점의 깊이 전용 그림자 맵을 만듭니다. |
| `CopyPass` | `passes/copy_pass.hpp`, `passes/copy_pass.cpp` | offscreen 색 이미지를 swapchain 이미지로 복사합니다. |
| `BatchList` | `scene/batch_list.hpp`, `scene/batch_list.cpp` | visible 목록을 배치로 묶고 연속된 `InstanceData` 배열을 만듭니다. |
| `InstanceUploader` | `upload/instance_upload.hpp`, `upload/instance_upload.cpp` | 프레임 슬롯별 persistent mapped 인스턴스 버퍼를 관리합니다. |
| `Camera` / `CameraController` | `camera/camera.*`, `camera/camera_controller.*` | 카메라 값과 Free Fly 입력을 처리합니다. |
| `MeshRegistry` / `MeshUploader` | `mesh/mesh_registry.*`, `mesh/mesh_upload.*` | GPU 메시 버퍼와 업로드를 관리합니다. |
| `TextureRegistry` / `TextureUploader` | `texture/texture_registry.*`, `texture/texture_upload.*` | GPU 텍스처와 업로드, bindless 텍스처 인덱스 또는 per-texture descriptor set 반환을 관리합니다 (5-A4). |
| `AsyncUploadQueue` | `upload/upload_queue.*` | 업로드 배치의 command buffer·fence·staging·timestamp를 관리하고 그래픽스 제출용 세마포어를 신호합니다 (5-C2). |
| `BindlessHeap` | `descriptor/bindless_heap.*` | bindless descriptor 인덱스의 결정적 할당·해제·상한 계약을 관리합니다 (5-A1). |
| `BindlessMaterialSet` | `descriptor/material_set.*` | set 1의 고정 크기 텍스처·재질 descriptor 배열과 프레임 레인별 재질 UBO를 관리합니다 (5-A2). 5-A4부터 재질 슬롯은 레인 로컬이고 set 1은 파이프라인당 한 번 bind합니다. |

---

## 4. RenderGraph와 TransientPool

### 4.1 왜 그래프가 필요한가

패스가 하나일 때는 `Renderer::record`가 "지금 ScenePass를 실행한다"고 직접 호출하면 충분했습니다.
하지만 패스가 여러 개가 되면 다음 문제가 생깁니다.

- 그림자 맵을 만든 뒤에 씬 패스가 그 맵을 읽어야 합니다.
- 하늘을 먼저 그린 뒤 씬 패스가 그 위에 덮어써야 합니다.
- 씬 패스가 깊이를 쓴 뒤 그리드 패스가 그 깊이를 읽어야 합니다.
- offscreen 이미지는 씬 패스가 쓰고 복사 패스가 읽은 뒤 다음 프레임에 재사용되어야 합니다.
- 이미지의 용도가 바뀌면 그 전에 배리어를 넣어야 합니다.

`RenderGraph`는 이 순서를 사람이 매번 손으로 맞추지 않도록, 패스가 읽고 쓰는 자원을 선언하게 합니다.

### 4.2 선언과 컴파일

패스는 `PassDesc`에 이름, 읽는 자원과 usage, 쓰는 자원과 usage, 실행 콜백을 담아 추가합니다.
`RenderGraph::compile()`은 다음을 검사하고 계산합니다.

1. 읽는 자원을 생산하는 패스가 있는지 확인합니다.
2. 패스 사이의 의존성을 위상 정렬합니다. 의존성이 같으면 선언 순서를 유지합니다.
3. 순환 의존성과 중복 쓰기를 오류로 거부합니다.
4. 각 자원의 첫 사용부터 마지막 사용까지 수명을 계산합니다.
5. 패스 앞에 필요한 자원 배리어를 계획합니다.
6. 마지막 자원 상태를 `Present`나 `ColorAttachmentOptimal` 같은 종료 상태로 맞추는 배리어를 계획합니다.

컴파일 결과는 `CompileResult`에 패스 순서, 배리어 계획, 자원 수명이 들어갑니다.
그래프에 문제가 있으면 `Renderer::record`는 오류를 로그로 남기고, `ScenePass`만 직접 기록하는 예전 경로로 폴백합니다.
검증 오류 종류, 위상 정렬, 자원 수명, 배리어 기록 규칙, `TransientPool` 동작은 [render-graph.md](../03-pipeline/render-graph.md)에 단계별로 정리되어 있습니다.

### 4.3 persistent 자원과 transient 자원

- **persistent 자원**은 프레임 밖에서 소유자가 오래 들고 있는 자원입니다. swapchain 색 이미지, `FrameLoop`의 깊이 이미지, `ShadowPass`의 그림자 맵이 여기에 해당합니다. 그래프에는 `importResource`로 가져옵니다.
- **transient 자원**은 그래프가 `createResource`로 만들고, `TransientPool`이 실제 이미지를 빌려주는 자원입니다. 멀티패스의 중간 색상 이미지가 대표적입니다.

`TransientPool`은 형식·크기·밉 수·용도가 모두 같은 할당을 키로 캐시합니다.
프레임이 끝나면 이미지를 파괴하지 않고 풀에 돌려주기 때문에, 다음 프레임은 같은 이미지를 다시 씁니다.
그래서 300프레임을 돌려도 transient 메모리가 늘어나지 않습니다.
현재는 메모리 aliasing을 하지 않고, 동시에 살아 있는 서로 다른 자원은 서로 다른 이미지를 씁니다.

---

## 5. ScenePass

`ScenePass`는 월드의 오브젝트를 색상·깊이 부착물에 그리는 메인 패스입니다.
현재 `ScenePass`는 여러 그리기 경로를 우선순위에 따라 선택합니다.

- **GPU 컬링·다중 간접 경로**: GPU 작성 간접 인수(단독 GPU cull 또는 구간별 multi indirect)를 소비합니다 (5-C4~C6).
- **간접 경로**: CPU visible 목록으로 만든 간접 인수를 `drawIndirect`/`drawIndexedIndirect`로 기록합니다 (5-B2).
- **다중 드로우 경로**: 연속된 같은 mesh·pipeline 구간을 `drawMulti` 번들로 기록합니다 (5-A3).
- **인스턴스 경로**: 배치 하나를 인스턴스 draw 하나로 기록합니다.
- **일반 경로**: 오브젝트마다 변환·색을 push constant로 넘기고 draw를 한 번 기록합니다.

### 5.1 descriptor set 구성

이 엔진의 씬 셰이더는 descriptor set을 여섯 층으로 씁니다.

| set | binding | 내용 |
|---|---|---|
| set 0 | binding 0 | 프레임 공통 uniform. view, projection, viewProjection, 방향광, ambient, 카메라 위치(`.w`는 IBL 최대 LOD), offscreen R/B 스왑 플래그 |
| set 1 | binding 0 | `sampler2D baseColorTextures[64]` bindless 텍스처 배열 (per-texture 모드에서는 단일 `sampler2D baseColorTexture`) |
| set 1 | binding 1 | `MaterialBuffer { MaterialData materials[64]; }` 재질 스칼라 배열 (bindless 모드만) |
| set 2 | binding 0, 1 | 그림자 파라미터 uniform과 그림자 맵 비교 샘플러 |
| set 3 | binding 0 | compute 패스가 만든 후처리 gain `sampler2D` (5-C3) |
| set 4 | binding 0 | 다중 간접 draw 오브젝트 레코드 storage buffer (5-C5, 다중 간접 경로에서만 bind) |
| set 5 | binding 0, 1, 2 | IBL `samplerCube` irradiance, `samplerCube` pre-filtered environment, `sampler2D` BRDF LUT (5-D1) |

set 0과 set 1은 `kFrameUniformSlots`개 슬롯을 두고 프레임 레인마다 하나씩 씁니다.
set 1의 텍스처 배열은 생성 시 모든 슬롯을 fallback으로 채우고, 텍스처 업로드·해제 때 해당 슬롯을 갱신합니다.
재질 배열은 프레임 레인마다 로컬 슬롯 0(fallback)과 최대 63개 재질을 채운 뒤 set 1을 파이프라인당 한 번 bind합니다.
재질 슬롯은 레인 로컬이라 64개 재질과 여러 in-flight 프레임이 겹쳐도 힙을 재할당하지 않습니다.
텍스처가 없거나 아직 로딩 중이면 fallback 텍스처 인덱스와 `useTexture = 0`을 사용해 샘플링을 건너뜁니다.
set 2는 그림자 맵이 꺼져 있어도 1x1 깊이 fallback을 묶어 파이프라인 layout이 항상 같도록 합니다.
set 3·5는 파이프라인을 바꿀 때 한 번 bind하고, set 4는 다중 간접 draw 구간에서만 bind합니다.
set 5의 세 이미지·descriptor는 `IBLProbe`가 Renderer 생성 시 한 번 만들며 descriptor는 프레임 중에 다시 기록하지 않습니다. 픽셀 데이터는 첫 프레임 GPU IBL 패스가 1회 기록합니다 (5-D3).

`--bindless off`에서는 같은 set 1이 `sampler2D baseColorTextures[64]` 대신 단일
`sampler2D baseColorTexture`를 받습니다. `TextureUploader`가 텍스처마다 descriptor set 하나를
발급해 view·sampler를 기록하고, `TextureRegistry`가 해제 때 pool에 반환합니다. 텍스처가 없는
오브젝트는 1x1 흰색 fallback 텍스처의 set을 bind합니다. 이때 ScenePass는 `descriptorBinds`로
장면 패스가 기록한 모든 descriptor set bind(frame·shadow·후처리·IBL·재질·오브젝트 레코드)를
합산해 bindless on/off를 같은 지표로 비교합니다.

### 5.2 push constant

bindless on에서는 `ObjectPushConstants` 80바이트를 씁니다.

| 필드 | 크기 | 의미 |
|---|---:|---|
| `transform` | 64바이트 | 일반 경로에서는 오브젝트 모델 행렬입니다. 인스턴스 경로에서는 사용하지 않고 인스턴스 속성에서 행렬을 받습니다. |
| `indices` | 16바이트 | uvec4. x=textureIndex, y=materialIndex, z=World/Clip 공간 구분(0/1), w=0입니다. |

bindless off에서는 `PerTextureObjectPushConstants` 96바이트를 씁니다.
`transform` 64바이트 뒤에 `color` vec4 16바이트와 `params` vec4 16바이트가 이어지며,
`params = {useTexture, metallic, roughness, space}`입니다.

`indices.z`(또는 `params.w`)가 0이 아니면 Clip 공간 경로로 보고 프레임의 viewProjection을 곱하지 않습니다.
이 경로는 Phase 1의 10만 삼각형 회귀 모드를 위한 것입니다.
bindless on은 base color factor와 metallic·roughness·useTexture를 set 1의 재질 uniform 배열에서 읽고,
off는 push constant에서 읽습니다.

### 5.3 셰이더 입력과 계약 검증

일반 경로의 `scene.vert`는 정점 입력 location 0(위치 vec3), 1(UV vec2), 2(노멀 vec3)를 받습니다.
인스턴스 경로의 `scene_instanced.vert`는 여기에 location 3~6(변환 행렬의 네 vec4 열), location 7(색 vec4)를 더 받습니다.

`scene_shader_contract`는 SPIR-V를 직접 읽어 다음 계약을 시작 시 확인합니다.

- 정점 입력 location과 성분 수가 기대값과 같은지
- bindless on은 push constant 80바이트, off는 96바이트인지
- frame uniform 블록 크기와 set/binding이 맞는지
- bindless on 프래그먼트는 base color sampler 배열(64)과 재질 uniform 배열을, off는 단일 sampler2D와 재질 uniform 배열 부재를 지키는지
- 그림자 uniform·sampler의 set/binding과 크기가 맞는지
- 다중 간접 셰이더는 set 4 binding 0 오브젝트 레코드 storage buffer가 있는지
- IBL 계약이 켜진 셰이더는 set 5 binding 0/1/2의 irradiance·pre-filtered cubemap과 BRDF LUT sampled image가 각각 비배열인지

bindless off용 셰이더는 `shaders/scene/pertexture/scene_pertexture.vert`,
`scene_pertexture_instanced.vert`, `scene_pertexture.frag`이며, 샌드박스가 같은 빌드에 함께
컴파일·배포합니다.

계약이 깨지면 파이프라인을 만들기 전에 로그와 assert로 명확히 실패합니다.
셰이더를 바꾸면 이 검증이 먼저 알려 주므로, layout 불일치가 조용히 지나가지 않습니다.

### 5.4 파이프라인 캐시

파이프라인은 상태 키로 캐시하고 생성자에서 미리 만들어 둡니다.
현재 키는 `kind`, `colorFormat`, `depthFormat`, `depthEnabled`입니다.

`kind`는 네 가지입니다.

- `UnitTriangle`
- `IndexedMesh`
- `InstancedUnitTriangle`
- `InstancedIndexedMesh`

색 부착물 형식은 swapchain 형식과 offscreen 회피 형식 두 가지가 있을 수 있으므로, 기본 설정에서는 파이프라인이 8개 만들어집니다.
프레임을 기록하는 동안에는 파이프라인을 새로 만들지 않고 캐시에서 골라 쓰기만 합니다.
`pipelineCreates`는 이 계약이 지켜졌는지 확인하는 지표입니다.

### 5.5 그리기 경로 선택 우선순위

`ScenePass::record`는 다음 우선순위로 경로를 고릅니다 (5-B2, 5-C4~C6).

1. **다중 간접 경로**: `resources.multiIndirectReady`이고 `resources.multiSegments`가 비어 있지 않다.
2. **GPU 컬링 경로**: `resources.gpuCullReady`이고 `resources.gpuCullObjects`가 비어 있지 않다.
3. **간접 경로**: `context.indirect`가 켜져 있고 `resources.indirectReady`가 참이다.
4. **다중 드로우 경로**: `context.multiDraw`가 켜져 있다.
5. **인스턴스 경로**: 아래 조건이 모두 맞는다.
   - `FrameContext::batchList`가 null이 아니다.
   - 인스턴스 업로드 뷰가 유효하고, 업로드한 인스턴스 수가 배치 목록의 인스턴스 수와 같다.
   - 배치가 하나 이상 있다.
   - 인스턴스용 파이프라인이 준비되어 있다.
6. **일반 경로**: 나머지 경우 `recordPerObject(..., indirect=false)`로 폴백한다.

간접 경로가 준비되지 않았거나 GPU 버퍼 업로드가 실패하면 `indirectReady`가 false가 되어
다음 경로로 내려갑니다. `--indirect`는 기본값이 `off`이며, 장치가 `drawIndirect`를
지원하지 않아도 같은 빌드가 일반 경로로 동작합니다.

인스턴스 경로는 배치마다 정점 버퍼 binding 0에 메시(또는 단위 삼각형 버퍼)를, binding 1에 인스턴스 버퍼를 묶습니다.
그리고 배치의 `firstInstance`와 `instanceCount`를 draw 호출에 넘겨 GPU가 인스턴스마다 다른 변환·색으로 그리게 합니다.
배치의 메시·재질·파이프라인 상태는 key에 들어 있으므로, 배치 하나를 그리는 데 descriptor set 변경도 최소화됩니다.

간접 경로와 다중 드로우 경로는 shared helper `recordPerObject` / `recordMultiDraw`의
bind·재질·push constant 캐시를 공유해 일반 경로와 같은 상태 전이 규칙을 유지합니다.
간접 기록은 오브젝트당 RHI 간접 draw를 하나씩 제출하므로 push constant를 오브젝트마다 바꿀 수 있고,
월드 순서와 visible 집합은 일반 경로와 같습니다.

자세한 배칭·업로드 규칙은 아래 §10에서 이어서 설명하고, 실제 순서와 실패 폴백은 [batching-instancing.md](../03-pipeline/batching-instancing.md), descriptor·파이프라인·셰이더 계산은 [passes/scene-pass.md](../03-pipeline/passes/scene-pass.md)에 있습니다.

### 5.6 ScenePass 통계

`ScenePassStats`는 마지막 기록에서 다음 값을 남깁니다.

- `draws`: 이번 프레임에 기록한 RHI draw 엔트리 수. `drawMulti` 번들은 1로 셉니다 (5-A3).
- `subDraws`: 번들 안의 실제 개별 draw 수입니다 (5-A3).
- `vertices`: 제출한 정점/인덱스 수(인스턴스 곱 포함)입니다 (5-A3).
- `instances`: 제출한 인스턴스 수입니다 (5-A3).
- `materialBinds`: set 1(bindless 배열 또는 per-texture set)을 bind한 횟수
- `frameSetBinds`: set 0을 bind한 횟수
- `descriptorBinds`: ScenePass가 기록한 모든 `bindDescriptorSet` 횟수(frame·shadow·후처리·IBL·재질, 다중 간접은 오브젝트 레코드 포함) (5-A4)
- `pipelineCreations`: 기록 중 만든 파이프라인 수. 0이어야 합니다.
- `indirectDraws`: `drawIndirect`/`drawIndexedIndirect`로 제출한 draw 수입니다 (5-B2).

---

### 5.7 Bindless 힙 계약 (5-A1)

`BindlessHeap`(`descriptor/bindless_heap.hpp` / `.cpp`)은 bindless descriptor
인덱스를 발급하는 결정적 풀입니다. `Renderer`가 하나를 소유하고, 5-A0의
`DeviceFeatures::descriptorIndexing`이 false면 비활성 상태로 남습니다.

| 항목 | 규칙 |
|---|---|
| 슬롯 종류 | `SampledImage`, `Sampler`, `UniformBuffer`, `StorageBuffer`, `StorageImage` |
| 상한 | 종류별 `kMaxBindlessDescriptors`(4096)와 장치 `maxPerStageDescriptor*` 중 작은 값 |
| 할당 순서 | 0부터 오름차순 |
| 해제·재사용 | LIFO. 마지막에 해제한 인덱스를 먼저 재사용 |
| 결정성 | 같은 할당·해제 순서는 항상 같은 인덱스 열을 만든다 |
| 상한 초과 | `BindlessHeapError::HeapFull`과 `kInvalidBindlessIndex`로 명시적 거부 |
| 잘못된 해제 | 범위 밖은 `InvalidIndex`, 이미 해제한 슬롯은 `AlreadyFreed` |
| 미지원 환경 | `enabled=false`, 모든 할당이 `Unsupported` |

5-A2부터 `BindlessMaterialSet`이 고정 크기 descriptor 배열 두 개를 소유합니다.

- set 1, binding 0: `sampler2D baseColorTextures[64]` — `SampledImage` 인덱스로 접근
- set 1, binding 1: `MaterialBuffer { MaterialData materials[64]; }` — 레인 로컬 재질 슬롯 인덱스로 접근

`Renderer`는 텍스처·재질 슬롯 수(64)로 힙을 활성화하고, 시작 직후 fallback 텍스처 1개와
fallback 재질 1개를 예약하므로 `totalAllocated`는 2 이상입니다. 텍스처 배열의 모든 슬롯은
생성 직후 1x1 흰색 fallback으로 채워져 unbound descriptor가 없습니다. 재질 배열은 프레임
레인마다 별도 UBO와 set 1을 쓰며, 0번 fallback을 제외한 사용자 슬롯은 레인 로컬입니다.
`beginFrame()`이 레인을 초기화하므로 in-flight 프레임이 여러 개여도 재질 슬롯 때문에 공유
힙이 가득 차지 않고 힙 재할당도 없습니다 (5-A4).

텍스처 누락·예약 상태는 fallback 인덱스와 `useTexture = 0`으로 처리하고, 노멀 없는 메시는
정점 셰이더에서 +Z 기본 노멀로 대체합니다.

5-A4부터 `BindlessHeapStats`와 `Renderer::GraphStats`는 `allocationCount`, `reallocationCount`,
`memoryBytes`를 함께 남깁니다. 고정 배열 힙은 생성 뒤 풀을 다시 할당하지 않으므로 프레임 중
`bindlessReallocations`는 0입니다. `bindlessMemoryBytes`는 힙 메타데이터와 프레임 레인별 재질 UBO
바이트이며, bindless off에서는 0입니다. 텍스처는 여전히 `SampledImage` 힙 슬롯을 쓰고,
per-texture 경로는 256개 set까지 발급하는 별도 pool을 씁니다.

---

### 5.8 간접 버퍼 계약과 업로드 (5-B1, 5-B2)

`IndirectBuffer`(`indirect_buffer.hpp` / `.cpp`)은 간접 draw 인수 배열을
프레임 슬롯별로 관리하는 결정적 CPU 계약입니다. `Renderer`의 `IndirectDrawPath`가
비인덱스용과 인덱스용 두 인스턴스를 소유하며, 5-A0의 `DeviceFeatures::drawIndirect`가
false면 비활성 상태로 남습니다.

| 항목 | 규칙 |
|---|---|
| draw 인수 형식 | 비인덱스 16바이트(`vertexCount`, `instanceCount`, `firstVertex`, `firstInstance`), 인덱스 20바이트(추가로 `indexCount`, `firstIndex`, `vertexOffset`) |
| 프레임 슬롯 | `kIndirectBufferFrameSlots` = `kFrameUniformSlots`(16). `frameIndex % frameSlots`로 정한다 |
| 슬롯 상한 | 한 슬롯에 `kMaxIndirectDrawsPerFrame`(131072) draw 인수 |
| 슬롯 배치 | 슬롯 `s`의 논리 시작 오프셋은 `s * maxDrawsPerFrame * stride` |
| 기록 | 첫 기록 때 슬롯 스토리지를 한 번만 지연 할당하고 이후 재사용 |
| 결정성 | 같은 frameIndex와 같은 인수열은 같은 슬롯·오프셋·바이트 배열을 만든다 |
| 상한 초과 | `IndirectBufferError::CapacityExceeded`, 슬롯 내용을 바꾸지 않음 |
| 종류 불일치 | `IndirectBufferError::ModeMismatch` |
| 미지원 환경 | `enabled=false`, 모든 기록이 `Unsupported` |

`viewFor(frameIndex)`가 슬롯·바이트 오프셋·stride·count·인수 바이트를 담은
제출 뷰를 돌려줍니다. 5-B1은 인수 계약과 CPU 스토리지 수명만 고정했고,
5-B2가 실제 GPU 버퍼 생성·RHI `drawIndirect` 기록·컬링 결과 연결을 맡았습니다.

5-B2부터 `IndirectBufferUploader`(`indirect_buffer.hpp` / `.cpp`)가 이 CPU
바이트를 GPU 간접 버퍼로 옮기고, `IndirectDrawPath`(`indirect_path.hpp` /
`.cpp`)가 두 모드의 버퍼·업로더·제출 뷰를 묶어 `Renderer`의 `record()` 안에서
매 프레임 `prepare()`를 호출합니다.

| 항목 | 5-B2 규칙 |
|---|---|
| GPU 버퍼 | 모드별로 `BufferUsage::Indirect` 연속 버퍼 하나를 첫 업로드 때 지연 할당 |
| 버퍼 크기 | `frameSlots * slotBytes` = `16 * (131072 * stride)` |
| 슬롯 배치 | CPU 계약과 같은 `byteOffset = frameSlot * slotBytes` |
| 업로드 | 해당 프레임 슬롯의 기록된 draw 인수 바이트만 복사하고 `IndirectGpuView`를 반환 |
| 메모리 성질 | 기본 `HostVisible \| HostCoherent` 매핑, `device.waitIdle()` 뒤 해제 |
| 인수 생성 | `context.drawList` 월드 순서를 그대로 돌며 인덱스 메시는 `drawIndexedIndirect`, 나머지는 `drawIndirect` 인수로 나눠 기록 |
| 제출 | push constant가 오브젝트마다 달라 오브젝트당 간접 draw 호출 하나(`drawCount = 1`)를 기록 |
| 준비 실패 | 인수 기록·할당·업로드 실패 시 `ready = false`로 두고 ScenePass가 다중·인스턴스·일반 경로로 폴백 |
| 기본값 | `--indirect off`이며 장치가 `drawIndirect`를 지원하지 않으면 경로 자체가 비활성 |
| 통계 | `indirectDraws`, `indirectUploadBytes`, `indirectBuffers`, `indirectBufferBytes`, `indirectAllocations` (5-C6부터 GPU cull/multi writer 슬롯 포함) |

`IndirectDrawPath::prepare()`는 `context.indirect`가 꺼져 있거나 업로드할 인수가
없으면 해당 슬롯의 뷰와 통계를 비웁니다. 비인덱스와 인덱스 인수는 서로 다른
GPU 버퍼에 나뉘어 올라가며, ScenePass의 간접 기록은 각 버퍼의 `byteOffset`과
stride로 오브젝트 순서에 맞는 인수를 읽습니다. 간접 기록 자체의 비용 비교 측정은 Phase 5 벤치마크에 기록되어 있으며, 간접·GPU 컬링·다중 간접 경로는 비용과 슬롯 메모리 때문에 기본값 `off`를 유지합니다.

---

## 6. EnvironmentPass

`EnvironmentPass`는 하늘(procedural·cubemap)과 grid 파이프라인을 소유합니다.
sky의 역투영·구름·헤이즈·cubemap 샘플링과 grid의 교점·깊이 테스트·LOD·프리셋은 [passes/environment-pass.md](../03-pipeline/passes/environment-pass.md)에서 자세히 다룹니다.

- **Sky**: 화면 전체를 덮는 삼각형을 그리고, inverse view-projection으로 화면 방향을 월드 방향으로 되돌려 절차적 하늘 그라디언트를 칠하거나 pre-filtered environment cubemap을 샘플링합니다 (`--skybox procedural|cubemap|off`, 기본 `cubemap`). 깊이 테스트와 깊이 쓰기를 끄고, 씬보다 먼저 Clear 상태에 그립니다.
- **Grid**: 카메라 광선과 XZ 평면의 교점을 셰이더에서 계산해 그리드를 그립니다. minor/major 선, 거리 페이드, X/Z 축 색, 원점 표시를 지원합니다.

환경 프리셋은 `dark`, `neutral`, `scientific` 세 가지입니다.
프리셋은 하늘 색과 그리드 명도를 바꾸고, X/Z 축 색은 프리셋과 무관하게 고정입니다.

그리드 평면은 `Y=+0.02`에 있습니다.
기본 데모의 바닥면은 `Y=0`에 있으므로, 그리드가 바닥보다 살짝 위에 있어서 선이 바닥에 묻히지 않고 보입니다.
그리드 파이프라인은 깊이 테스트를 `LessOrEqual`로 켜고 깊이 쓰기는 끄며, 알파 블렌딩을 켭니다.
그래서 씬 오브젝트 뒤에 있는 그리드는 오브젝트에 가려지고, 바닥 위의 그리드는 바닥에 덮이지 않습니다.

실행 중에는 `1`로 그리드, `2`로 skybox 모드(procedural·cubemap·off), `3`으로 프리셋을, `4`로 볼륨 전송 함수 프리셋(7종)을 바꿉니다.
`Home`은 장면 전체가 보이게 카메라를 맞추고, `R`은 시작 카메라 자세와 속도 배율 1.0으로 되돌립니다.
이 단축키들은 `CameraController`가 아니라 `Engine::handleEnvironmentKeys`가 처리합니다.

### 6.1 볼륨 전송 함수(tf) 데이터 모델 (6-C3)

`passes/volumetric/transfer_function_model.*`가 과학 데이터 값을 색·투명도로 매핑하는 중립 데이터 모델과 프리셋을 제공합니다.

- `TransferFunctionModel`은 입력 정규화 범위(`minValue..maxValue`, `[0,1]`로 정규화·클램프), 1D LUT 해상도(기본 256, 16..1024), 컬러맵 프리셋, 위치 오름차순 제어점 목록(`position`, `opacity`, 최소 2·최대 32개), texel 색 모드 여부를 가집니다.
- 컬러맵 프리셋은 `blue-red`, `blackbody`, `grayscale`, `viridis`입니다. TF 프리셋은 기존 `texel`, `blue-red`, `blackbody`, `grayscale`에 `bone`, `soft-tissue`, `air`를 더한 7종입니다.
- `validateTransferFunctionModel()`은 범위·LUT 해상도·제어점 개수/위치/순서/투명도/유한성을 검사해 `TransferFunctionErrorCode`로 거부합니다.
- `generateTransferFunctionLut()`와 `generateTransferFunctionLutRange()`가 결정적 LUT를 만들고 FNV-1a 64 해시를 계산합니다. `serializeTransferFunctionModel()`/`parseTransferFunctionModel()`은 `nxt-tf 1` 정규 문자열의 직렬화 왕복을 제공하며, 프리셋 키는 `nxt.tf.<name>`이고 모델 해시는 직렬화 문자열 해시입니다.
- GPU `VolumeTransferFunction`은 256×1 RGBA32F 활성 LUT 이미지 하나를 소유합니다. `Engine::setTransferFunction()`/`setTransferFunctionPreset()`이 검증 후 예약하고 `Engine::pumpFrame()` 안의 `pumpTransferFunctionUpload()`가 `tfUploadBytesPerFrame` 예산 안에서 LUT를 생성·스테이징한다. 완료 프레임에 GPU 유휴를 기다려 LUT 이미지를 원자적으로 덮어쓰고 활성 모델·해시를 교체하며, 그 전까지 이전 LUT와 모델을 유지합니다. 잘못된 모델은 활성 상태를 바꾸지 않고 거부됩니다.
- `--tf`가 7개 프리셋을, `--tf-upload-bytes`가 프레임당 LUT 예산(기본 4096B)을 정합니다. 벤치마크 로그 `benchmark: transfer function`과 JSON `transferFunction` 객체에 키·해시·LUT 해상도·컬러맵·업로드 상태를 기록합니다.
- tf 제어점 UI 편집기는 7-D2 범위입니다.
- 6-C5: `Renderer::setVolumeRayMarchSteps()`/`VolumetricRayMarchPass::setRayMarchSteps()`는 파이프라인을 다시 만들지 않고
  다음 프레임 push constant의 스텝 수만 갱신합니다. 중립 `nxt.volume.rayMarchSteps` Live 변경의 렌더러 연결점입니다.

---

## 7. ShadowPass

`ShadowPass`는 방향광 시점에서 깊이 전용 패스를 한 번 실행해 그림자 맵을 만듭니다.

- 그림자 맵 형식은 `D32_SFLOAT_S8_UINT`입니다.
- 기본 해상도는 2048×2048이고, 메모리는 약 32 MiB입니다.
- 해상도는 `--shadow-size`로 1024/2048/4096 중 고를 수 있고, PCF는 `--shadow-pcf on|off`로 켜고 끕니다.
- 그림자 맵은 씬의 World 공간 경계 상자를 빛 방향에 맞춰 직교 투영으로 계산하고, 텍셀 크기에 맞춰 스냅합니다.
- `castsShadow=false`인 오브젝트는 그림자 맵에 그리지 않고 경계 계산에서도 제외합니다. 바닥면이 대표적인 예입니다.
- 그림자 패스는 메시가 없거나 Clip 공간인 오브젝트를 건너뜁니다.

그림자 맵을 샘플링할 때는 normal offset으로 표면 위치를 노멀 방향으로 살짝 옮긴 뒤, 빛 공간 좌표로 변환해 비교합니다.
그림자 맵의 UV 범위를 벗어나거나 깊이 범위를 벗어난 픽셀은 그림자가 없는 것으로 처리합니다.
그림자가 생기지 않아야 할 곳에 어두운 자국이 생기는 문제를 막기 위한 처리입니다.

기본 bias 값은 상수 1.230, 기울기 1.750, 최대 0, 노멀 오프셋 0.001입니다.
그림자 해상도·PCF·bias 비교는 [phase4-c4.md](../../benchmarks/phase4/phase4-c4.md)에 있습니다.
캐스터 경계·행렬 계산·set 2·배리어·PCF 셰이더 계산은 [passes/shadow-pass.md](../03-pipeline/passes/shadow-pass.md)에 자세히 정리되어 있습니다.

---

## 8. 재질과 조명

### 8.1 재질 데이터

재질은 base color factor, base color 텍스처, metallic, roughness를 가집니다.
`SceneProxy`에는 게시 시점의 재질 스냅샷이 들어가므로, 렌더러는 재질 핸들을 다시 조회하지 않고 바로 재질 값을 씁니다.

재질 스칼라 값은 파이프라인 키에 넣지 않습니다.
파이프라인은 상태만으로 캐시하고, bindless off에서는 metallic·roughness·base color를 push constant로
draw마다 넘기며, bindless on에서는 set 1 재질 uniform 배열에 채웁니다.
그래서 재질 수가 늘어도 파이프라인 수가 재질 수만큼 늘어나지 않습니다.

### 8.2 조명 계산

`scene.frag`(및 indirect·per-texture 변형)는 Lambert 확산, GGX 거친 표면 반사, IBL 환경광을 계산합니다.

1. base color를 fragColor와 base color 텍스처에서 만듭니다.
2. `metallic`과 `roughness`로 F0, diffuse, specular를 계산합니다.
3. Lambert 확산과 GGX specular에 방향광 색과 그림자 계수를 곱합니다.
4. ambient를 더합니다.
5. IBL로 확산 환경광과 시점 의존 반사를 더합니다 (5-D1, 5-D2).
   - `N = normalize(worldNormal)`, `V = normalize(cameraPosition.xyz - worldPos)`, `R = reflect(-V, N)`.
   - irradiance cubemap으로 `baseColor * (1 - metallic) * irradiance`를 구합니다.
   - pre-filtered cubemap을 `roughness * max(frame.uCameraPosition.w, 0.0)` LOD로 샘플링하고 BRDF LUT와 F0를 곱합니다.
   - camera position은 `FrameUniforms::cameraPosition.xyz`, `cameraPosition.w`는 pre-filtered cubemap 최대 LOD이며 `ScenePass::record()`가 `ScenePassResources::iblMaxLod`로 채웁니다.
   - `--ibl off`는 zero cubemap·zero BRDF LUT·최대 LOD 0이라 IBL 기여가 0입니다. `--skybox procedural`은 배경만 바꾸고 재질의 IBL 반사는 유지합니다.

Clip 공간 회귀 경로는 조명 계산 없이 base color를 그대로 출력합니다.
점광·스폿광·CSM·동적 환경 맵은 아직 없고, 출력 톤매핑은 Phase 5-D4의 `PostProcessPass`(HDR bloom·ACES tonemap)가 담당합니다.

재질 1개/8개와 조명 on/off 비교는 [phase4-b4.md](../../benchmarks/phase4/phase4-b4.md)에 있습니다.

---

## 9. 멀티패스와 offscreen 복사

offscreen 형식 선택, R/B 채널 스왑, `CopyPass` 배리어와 transient 재사용은 [passes/copy-pass.md](../03-pipeline/passes/copy-pass.md)에서 자세히 다룹니다.

`multipass`가 켜져 있으면 씬 색을 swapchain 이미지에 바로 그리지 않고, transient offscreen 이미지에 먼저 그립니다.
그리고 `CopyPass`가 offscreen 이미지를 swapchain 이미지로 복사합니다.

이 경로는 렌더 그래프가 색 자원을 패스 사이에 넘기고, 마지막 레이아웃을 Present로 되돌리는지 확인하는 기준 경로이기도 합니다.

WSLg dzn 드라이버에서는 `B8G8R8A8_SRGB` 일반 이미지를 render pass 색 부착물로 쓰면 장치 손실이 생깁니다.
그래서 엔진은 offscreen 색 부착물로 같은 U/SRGB 성질의 RGBA 형식을 고르고, swapchain 형식과 offscreen 형식에 대해 파이프라인을 각각 만듭니다.
또한 offscreen에 그리는 셰이더가 R/B를 맞바꾸고 clear 색도 맞바꿔서, raw `copyImage` 결과가 BGRA swapchain에 올바르게 표시되도록 합니다.

이 우회는 [issues/0002](../../issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md)에 자세히 기록되어 있습니다.
멀티패스는 샌드박스 기본값으로 켜져 있습니다.

---

## 10. 배칭과 인스턴싱

`BatchKey` 비교 규칙, 두 번 훑기 알고리즘, 16슬롯 업로드와 폴백 조건은 [batching-instancing.md](../03-pipeline/batching-instancing.md)에 단계별로 정리되어 있습니다.

### 10.1 BatchList

`BatchList`는 컬링된 visible 오브젝트 목록을 배치로 묶습니다.

배치 키 `BatchKey`는 다음 값으로 이루어집니다.

- 메시 핸들
- base color 텍스처 핸들
- metallic
- roughness
- 공간(World/Clip)
- 파이프라인 종류(단위 삼각형/인덱스 메시)

색은 배치 키에 넣지 않고 인스턴스 데이터로 넘깁니다.
그래서 같은 메시·재질이라도 색만 다르면 한 배치에 묶입니다.

`BatchList`는 두 번 훑어서 배치를 채웁니다.
첫 번째 훑기에서 첫 등장 순서로 배치를 만들고, 두 번째 훑기에서 각 배치의 인스턴스 배열을 연속으로 채웁니다.
배치 안의 인스턴스 순서는 visible 순서를 유지하므로, 컬링 결과가 같으면 draw 순서도 항상 같습니다.

`InstanceData`는 80바이트입니다.
변환 행렬 `Mat4`가 64바이트, 색 `Vec4`가 16바이트입니다.

### 10.2 InstanceUploader

`InstanceUploader`는 프레임 슬롯마다 인스턴스 버퍼를 하나씩 둡니다.
슬롯 수는 `kFrameUniformSlots`와 같은 16개이고, 각 슬롯은 host-visible·host-coherent 메모리로 한 번 매핑해 둡니다.

프레임이 시작되면 `Renderer::record`가 이번 프레임의 인스턴스 배열을 해당 슬롯에 `memcpy`합니다.
버퍼는 capacity가 부족할 때만 2의 거듭제곱으로 키우고, 프레임마다 새로 할당하지 않습니다.
슬롯은 `frameIndex`로 정해지고, 그 레인의 이전 제출이 fence로 끝난 뒤에만 다시 쓰므로 in-flight 프레임의 데이터를 덮어쓰지 않습니다.

dzn에서는 렌더 루프 중 인스턴스 버퍼를 새로 할당하면 장치 손실이 생기는 사례가 있어, 인스턴싱이 켜져 있으면 `Renderer` 생성 시 `InstanceUploader::reserveAll(16)`으로 슬롯을 미리 준비합니다.
워밍업 뒤에는 `instanceAllocations`가 늘어나지 않아야 합니다.

### 10.3 인스턴스 버퍼를 셰이더에 연결하기

인스턴스 경로의 vertex layout은 binding 두 개를 씁니다.

- binding 0: 메시 정점 또는 단위 삼각형 정점, `VertexInputRate::Vertex`
- binding 1: 인스턴스 버퍼, `VertexInputRate::Instance`, stride 80바이트

`scene_instanced.vert`는 binding 1의 데이터를 location 3~6(행렬 열 vec4 네 개)과 location 7(색 vec4)로 받습니다.
정점 셰이더는 `mat4(inTransform0, inTransform1, inTransform2, inTransform3)`으로 인스턴스 변환을 만들고, `inColor`를 `fragColor`로 넘깁니다.
나머지 노멀·UV·조명 계산은 일반 경로와 같은 `scene.frag`를 공유합니다.

draw 호출에는 배치의 `instanceCount`와 `firstInstance`를 넘깁니다.
`firstInstance`는 인스턴스 버퍼 안에서 그 배치가 시작하는 인덱스이고, GPU는 `firstInstance + i`번째 인스턴스 데이터를 읽습니다.

### 10.4 인스턴스 경로의 기본값과 폴백

샌드박스는 `instancing`이 기본으로 켜져 있습니다.
`ScenePass`는 배치 목록과 업로드 뷰가 유효하면 자동으로 인스턴스 경로를 선택하고, 그렇지 않으면 일반 경로로 폴백합니다.
`--instancing off`는 같은 빌드에서 일반 경로와 비교하기 위한 스위치입니다.

10만 인스턴스 비교 결과는 [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md)에 있습니다.
그림자를 끈 상태에서 draw가 98,910개에서 1개로 줄었고, 인스턴스 버퍼는 약 40MiB, 업로드는 프레임당 약 7.55MiB였습니다.
그림자를 켜면 그림자 패스가 아직 오브젝트마다 draw를 기록하므로, 그림자 패스가 주요 병목으로 남아 있습니다.

---

## 11. 카메라와 입력

입력 상태, 키·마우스 라우팅, Free Fly 업데이트 순서, 피킹은 [camera-and-input.md](../03-pipeline/camera-and-input.md)에 정리되어 있습니다.

`Camera`는 eye(위치), target(바라보는 점), up(위쪽 방향), FOV, aspect, near, far를 값으로 가집니다.
잘못된 값은 생성·갱신 시 `CameraError`로 거부합니다.
`view()`는 lookAt 뷰 행렬을, `projection()`은 원근 또는 정사영 투영 행렬을 만듭니다.
행렬을 캐시하지 않으므로 이동·회전·줌 결과가 다음 계산에 바로 반영됩니다.

`CameraController`는 엔진이 넘긴 `CameraInput`을 카메라 이동으로 바꿉니다.

- `W/S`: 실제 시선 방향으로 전진·후진
- `A/D`: 시선과 up에서 만든 오른쪽 축으로 좌우 이동
- `Space`/`Shift`: 카메라 up 축 기준 상승·하강
- 우클릭 드래그: 시선 회전, pitch는 ±89도 제한, roll 고정
- 중클릭 드래그: 팬
- 휠: 돌리 이동 또는 우클릭 중 속도 배율 조절
- 이동은 `deltaSeconds`에 비례하고 대각 이동은 정규화해 축 이동과 같은 속도를 유지합니다.

환경·볼륨 토글(`1`, `2`, `3`, `4`)과 초기화(`Home`, `R`)는 `CameraController`가 아니라 엔진이 처리합니다.
입력 키 매핑은 Wayland에서는 evdev 키코드, Win32에서는 가상 키 코드로 들어옵니다.

---

## 12. 메시와 텍스처가 GPU에 올라가는 과정

로딩 worker, 프레임 예산 업로드, 씬 세대·취소·종료 순서는 [async-asset-loading.md](../03-pipeline/async-asset-loading.md)에서 다룹니다.

### 12.1 메시 업로드

```mermaid
flowchart TD
    A["1. AssetManager가 CpuMesh 준비 - 파싱 완료"] --> B["2. AssetLoader::pumpMeshes()가 MeshUploadData 생성"]
    B --> C["3. MeshUploader::upload()가 GPU로 복사"]
    C --> C1["staging 버퍼에 데이터 쓰기"]
    C --> C2["device-local 버퍼로 복사 - command buffer 제출"]
    C --> C3["fence로 GPU 완료 대기"]
    C --> C4["staging, command buffer, fence 파괴"]
    C --> D["4. GpuMesh 생성 - device-local 버퍼 참조"]
    D --> E["5. MeshRegistry::add()로 등록, 핸들 반환"]
    E --> E1["핸들 고갈 시 GpuMesh 버퍼 즉시 파괴 - 누수 방지"]
    E --> F["6. World의 SceneProxy에 메시 핸들 할당"]
    F --> G["7. 다음 프레임부터 컬링과 draw에 사용"]
```

### 12.2 텍스처 업로드

```mermaid
flowchart TD
    A["1. Engine::requestTexture()가 예약 GPU 핸들 즉시 반환"] --> A1["2. worker가 glTF base color 이미지를 RGBA8 CpuImage로 디코딩"]
    A1 --> A2["3. AssetLoader::pumpTextures()가 TextureLoadCompleted를 소비"]
    A2 --> B["4. Engine이 TexturePixelFormat을 RHI format으로 매핑"]
    B --> C["5. Renderer::fillTexture()"]
    C --> D["6. TextureUploader::upload()"]
    D --> D1["staging에 밉 0 기록"]
    D --> D2["buffer-to-image copy"]
    D --> D3["blit으로 나머지 밉 생성"]
    D --> D4["모든 밉을 ShaderReadOnlyOptimal로 전이"]
    D --> D5["fence 대기 후 image view 생성"]
    D --> D6["bindless: 배열 슬롯 할당·모든 레인 갱신 / per-texture: set 발급·기록"]
    D --> E["7. TextureRegistry::fill() - 예약 슬롯 채움"]
    E --> F["8. World의 SceneProxy.texture는 이미 예약 핸들을 들고 있음"]
    F --> G["9. ScenePass가 set 1을 bind (bindless는 파이프라인당 1회)"]
    G --> H["10. scene.frag가 UV로 sampler2D sampling"]
```

- descriptor set은 텍스처 업로드 때 만들어지지만, 예약 슬롯이 채워지기 전에는 어떤 프레임도 이 set을 쓰지 않습니다.
- 텍스처가 없거나 로딩 중이면 `ScenePass`가 1x1 흰색 fallback을 묶고 `useTexture = 0`으로 sampling을 생략합니다.
- 로드 실패는 예약 슬롯을 파괴하고, 해당 오브젝트만 `baseColorFactor` 단색으로 남깁니다.

### 12.3 비동기 업로드 큐 (5-C2)

`AsyncUploadQueue`는 슬롯 16개 링을 두고, 슬롯마다 역할별 command pool의 command buffer,
fence, timestamp query pool, staging buffer 목록을 소유한다. `MeshUploader::upload()`는
큐가 활성이면 버퍼 생성·staging 복사·command 기록을 helper로 나눠 수행하고 staging을
큐에 맡긴 뒤 반환한다. 업로드 큐 fence가 신호되면 큐가 staging buffer를 해제한다.
`Renderer::flushUploads()`가 열린 배치를 제출하고, `FrameLoop`은 acquire 직후 그래픽스
기록 전에 콜백을 실행해 반환된 세마포어를 그래픽스 submit의 `uploadWaitSemaphore`로
연결한다. CPU는 업로드 fence를 기다리지 않으며 업로드 슬롯 fence 대기만 `queueWaitNs`에
합산한다. bindless 텍스처 배열은 in-flight 프레임 중 descriptor set을 갱신할 수 없고
`vkCmdBlitImage`는 그래픽스 큐에서만 허용되므로, 해당 조건의 텍스처는 기존 동기 경로로
폴백하고 그 사실을 계약으로 유지한다.

---

## 13. 컬링

컬링은 화면에 보이지 않는 오브젝트를 미리 걸러 그릴 목록을 줄이는 작업입니다.

```mermaid
flowchart TD
    A["1. 카메라 프러스텀 계산"] --> B["2. 각 SceneProxy의 경계 상자(AABB)가 프러스텀과 교차하는지 검사"]
    B --> C["3. 교차하는 오브젝트만 DrawList에 추가"]
    C --> D["4. DrawList를 배치하거나 순서대로 그리기"]
```

병렬 컬링은 오브젝트 범위를 여러 청크로 나누어 worker 스레드가 동시에 검사합니다.
`Scheduler::waitIdle()`로 모든 청크가 끝나면 청크 순서대로 `DrawList`에 합칩니다.
그래서 `DrawList`의 순서는 항상 월드 순서와 같고, 같은 입력이면 같은 draw 순서가 나옵니다.

---

## 14. 통계와 벤치마크 리포트

Renderer와 Engine은 매 프레임과 벤치마크 끝에 다음 값을 남깁니다.

| 지표 | 의미 |
|---|---|
| `draws` | 마지막 프레임에 기록한 RHI draw 엔트리 수입니다. `drawMulti` 번들은 1로 셉니다. 그림자·하늘·그리드·복사 draw는 따로 셉니다. |
| `subDraws` | `drawMulti` 번들 안의 실제 개별 draw 수입니다 (5-A3). |
| `vertices` / `instances` | 제출한 정점/인덱스 수와 인스턴스 수입니다 (5-A3). |
| `batches` | 배치 수입니다. 인스턴싱이 켜져 있으면 `draws == batches`여야 합니다. |
| `instancesPerDraw` | 배치당 인스턴스 수의 중앙값입니다. |
| `materialBinds` | base color descriptor set을 bind한 횟수입니다. |
| `descriptorBinds` | frame·shadow·후처리·IBL·재질과 다중 간접 오브젝트 레코드 등 씬 패스가 descriptor set을 bind한 총 횟수입니다 (5-A4). |
| `descriptorUpdates` | 프레임 공통 uniform 슬롯과 업로드한 텍스처 descriptor를 기록한 누적 수입니다. 프레임 중에는 늘어나지 않아야 합니다. |
| `pipelines` / `pipelineCreates` | 살아 있는 씬 파이프라인 수와 기록 중 생성한 수입니다. 생성 수는 0이어야 합니다. |
| `shadowResolution` / `shadowMemoryBytes` | 그림자 맵 해상도와 메모리입니다. |
| `instanceUploadBytes` | 이번 프레임에 인스턴스 버퍼로 복사한 바이트입니다. |
| `instanceBuffers` / `instanceBufferBytes` / `instanceAllocations` | 살아 있는 인스턴스 슬롯 수, 총 바이트, 누적 할당 횟수입니다. |
| `transientBytes` | transient 풀에 캐시된 이미지 바이트 추정치입니다. |
| `bindlessAllocations` / `bindlessReallocations` | bindless 힙의 누적 할당 수와 풀 재할당 수입니다. 재할당은 0이어야 합니다 (5-A4). |
| `bindlessMemoryBytes` | bindless 힙 메타데이터와 레인별 재질 UBO 바이트입니다 (5-A4). |
| `indirectDraws` | 이번 프레임에 `drawIndirect`/`drawIndexedIndirect`로 기록한 draw 수입니다 (5-B2). |
| `indirectUploadBytes` | 이번 프레임에 간접 GPU 버퍼로 복사한 바이트입니다 (5-B2). |
| `indirectBuffers` / `indirectBufferBytes` / `indirectAllocations` | 살아 있는 간접 GPU 버퍼 수, 총 바이트, 누적 할당 횟수입니다 (5-B2, 5-C6부터 GPU cull/multi writer 슬롯 포함). |
| `cpu p50/p95`, `gpu p50/p95`, `fence p50/p95` | 프레임 시간 통계입니다. `p50`은 중앙값, `p95`는 95% 프레임이 이 시간 안에 들어온다는 뜻입니다. |
| `segments` | `record`, `cull`, `batch`, `graph`, `submit` 같은 구간별 시간입니다. |
| `computeCpu` / `compute` / `queueWait` | compute 제출 CPU 시간·GPU 시간·큐 대기 통계입니다 (5-C). |
| `iblGpu` / `postprocessGpu` / `iblBytes` / `postprocessBytes` | IBL 생성·후처리 GPU 시간과 persistent/transient 자원 메모리입니다 (5-D3~D5). |

측정 결과는 Phase 4 기준선인 [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md)와
Phase 5 측정인 [phase5-d5.md](../../benchmarks/phase5/phase5-d5.md)·[phase5-d6.md](../../benchmarks/phase5/phase5-d6.md)에 있습니다.

---

## 15. 코드 위치

`src/nxt/renderer/`는 루트의 공개 진입점과 구현 본체(`renderer.*`) 외에
`camera/`, `compute/`, `descriptor/`, `frame/`, `graph/`, `ibl/`, `indirect/`, `mesh/`, `passes/`,
`scene/`, `shadow/`, `texture/`, `upload/`, `world/`의 책임별 하위 폴더로 구성됩니다.
같은 클래스의 분리 구현 파일(`renderer_graph.cpp`, `scene_pass_record.cpp`, `indirect_gpu_writer_prepare.cpp`·`verify.cpp`)은
각 책임 폴더에 두고, 구현끼리만 공유하는 헤더는 `*_internal.hpp`와 PRIVATE CMake FILE_SET으로 구분합니다.

| 파일 | 역할 |
|---|---|
| `src/nxt/renderer/renderer.hpp` / `renderer.cpp` | Renderer 수명·자원·컬링·패스 리소스 연결 |
| `src/nxt/renderer/graph/renderer_graph.cpp` | Renderer 프레임 그래프 구성·패스 기록·그래프 통계 |
| `src/nxt/renderer/renderer_desc.hpp` / `renderer_stats.hpp` | 렌더러 생성 설정·offscreen 형식 선택과 프레임 통계 구조체 |
| `src/nxt/renderer/frame/frame_context.hpp` | 프레임 입력, 환경 설정, DrawList, BatchList, 조명 값 |
| `src/nxt/renderer/scene/batch_list.hpp` / `batch_list.cpp` | 배치 키, 인스턴스 데이터, 배치 목록 생성 |
| `src/nxt/renderer/upload/instance_upload.hpp` / `instance_upload.cpp` | 인스턴스 슬롯 업로더 |
| `src/nxt/renderer/indirect/indirect_buffer.hpp` / `indirect_buffer.cpp` | 간접 draw 인수 슬롯 계약과 GPU 업로더 (5-B1, 5-B2) |
| `src/nxt/renderer/indirect/indirect_path.hpp` / `indirect_path.cpp` | 간접 경로 버퍼·업로더·제출 뷰·통계 소유 (5-B2) |
| `src/nxt/renderer/indirect/indirect_gpu_writer.hpp` / `indirect_gpu_writer.cpp`·`indirect_gpu_writer_prepare.cpp`·`indirect_gpu_writer_verify.cpp`·`indirect_gpu_writer_internal.hpp` | GPU 컬링·다중 간접 writer의 슬롯 기록(본체), CPU 준비, 동기 검증, 내부 공유 계약 분리 (5-C4~5-C6) |
| `src/nxt/renderer/ibl/ibl_probe.hpp` / `ibl_probe.cpp` | persistent IBL 큐브맵·BRDF LUT 자원, set 5·스카이 set 0, GPU IBL 생성 파이프라인 소유 (5-D1, 5-D3) |
| `src/nxt/renderer/graph/render_graph.hpp` / `render_graph.cpp` | 패스 선언, 컴파일, 배리어, 수명 계산 |
| `src/nxt/renderer/graph/transient_pool.hpp` / `transient_pool.cpp` | transient 이미지 풀 |
| `src/nxt/renderer/passes/scene/scene_pass.hpp` / `scene_pass.cpp` | 씬 패스 수명·파이프라인 생성·그래프 선언·셰이더 계약 연결 |
| `src/nxt/renderer/passes/scene/scene_pass_record.cpp` / `scene_pass_internal.hpp` | 씬 패스 draw 기록 경로(간접·다중·인스턴스·일반)와 같은 클래스 구현끼리 공유하는 내부 상수 |
| `src/nxt/renderer/passes/environment/environment_pass.hpp` / `environment_pass.cpp` | 스카이박스와 그리드 |
| `src/nxt/renderer/passes/shadow/shadow_pass.hpp` / `shadow_pass.cpp` | 그림자 맵과 깊이 패스 |
| `src/nxt/renderer/passes/copy_pass.hpp` / `copy_pass.cpp` | offscreen에서 swapchain으로 복사 |
| `src/nxt/renderer/passes/frame_uniforms.hpp` / `frame_uniforms.cpp` | 프레임 공통 uniform |
| `src/nxt/renderer/passes/scene/object_push_constants.hpp` | 오브젝트 push constant |
| `src/nxt/renderer/passes/scene/scene_shader_contract.hpp` / `scene_shader_contract.cpp` | 셰이더 인터페이스 검증 |
| `src/nxt/renderer/shadow/shadow_matrix.hpp` / `shadow_matrix.cpp` | 방향광 그림자 행렬과 상수 |
| `src/nxt/renderer/world/scene_proxy.hpp` / `world/world.hpp` | 렌더 월드와 SceneProxy |
| `src/nxt/renderer/mesh/` | MeshRegistry, MeshUploader |
| `src/nxt/renderer/texture/` | TextureRegistry, TextureUploader, TextureSampler |
| `src/nxt/renderer/descriptor/bindless_heap.hpp` / `bindless_heap.cpp` | bindless 인덱스 풀과 결정적 할당 계약 (5-A1) |
| `src/nxt/renderer/descriptor/material_set.hpp` / `material_set.cpp` | set 1 텍스처·재질 descriptor 배열과 재질 UBO (5-A2) |
| `src/nxt/renderer/camera/` | Camera, CameraController, projection |
| `shaders/scene/scene.vert` / `scene.frag` | bindless 씬 셰이더 |
| `shaders/scene/pertexture/scene_pertexture.vert` / `scene_pertexture_instanced.vert` / `scene_pertexture.frag` | per-texture 대체 씬 셰이더 (5-A4) |
| `shaders/scene/scene_instanced.vert` | 인스턴스 씬 버텍스 셰이더 |
| `shaders/shadow/shadow.vert` / `shadow.frag` | 그림자 패스 셰이더 |
| `shaders/environment/sky.vert` / `sky.frag` | 절차적 하늘 셰이더 |
| `shaders/environment/sky_cubemap.frag` | pre-filtered cubemap 스카이박스 셰이더 (5-D1) |
| `shaders/environment/grid.vert` / `grid.frag` | 그리드 셰이더 |

---

## 16. 현재 한계와 더 읽을 문서

- 텍스처·재질 descriptor는 5-A2에서 고정 크기 배열(64 슬롯)로 연결했습니다. 재질 배열은 fallback 1슬롯을 포함해 한 프레임 레인에서 최대 63개 고유 재질을 담고, 초과분은 fallback으로 처리합니다.
- bindless off 경로는 텍스처 descriptor set을 최대 256개까지 발급할 수 있는 per-texture pool을 씁니다 (5-A4).
- 간접 경로는 5-B2에서 `IndirectDrawPath`와 `ScenePass` 간접 기록으로 연결했습니다.
  오브젝트마다 push constant가 달라 `drawCount = 1` 간접 draw를 제출하며, 기본값은 `off`입니다.
  GPU 컬링·다중 간접 경로(5-C4~C6)도 opt-in이며 기본값은 `off`입니다.
- 방향광 하나·상수 ambient·정적 환경 맵 IBL과 HDR bloom·ACES tonemap 후처리(5-D4)를 지원합니다.
  동적 환경 맵, 점광, 스폿광, CSM, FXAA/TAA는 아직 없습니다.
- 그림자 패스는 아직 오브젝트마다 draw를 기록하므로, 10만 캐스터에서는 그림자 패스가 병목으로 남습니다.
- WSLg dzn에서는 immediate present가 FIFO로 폴백되고, offscreen RGBA 우회와 인스턴스 슬롯 사전 할당이 필요합니다.
- 전체 문제 목록과 부채는 [phase5-d6.md](../../benchmarks/phase5/phase5-d6.md)와 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md)에 있습니다.

함께 읽으면 좋은 문서는 다음과 같습니다.

- [NXT Engine 아키텍처](../01-overview/architecture.md) — 전체 구조와 Phase 4·5 렌더링 아키텍처를 쉬운 말로 설명
- [rhi.md](rhi.md) — 정점 입력, 인스턴스 step rate, 장치 손실/OOM 정책
- [rendering.md](../03-pipeline/rendering.md) — 한 프레임의 렌더링 순서
- [render-graph.md](../03-pipeline/render-graph.md) — 그래프 적용 상세
- [passes/](../03-pipeline/passes/) — ScenePass·ShadowPass·EnvironmentPass·CopyPass 상세
- [batching-instancing.md](../03-pipeline/batching-instancing.md) — 배칭·인스턴싱 순서
- [phase4.md](../../roadmap/phase4.md) — Phase 4 전체 계약과 완료 조건
- [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md) — Phase 4 기준선과 Phase 5 인계

## 5-C3 compute 패스

`ComputePass`가 1x1 RGBA32F post-process gain 이미지를 프레임 슬롯별로 만들고 `shaders/compute/postprocess_gain.comp`을 실행한다. `AsyncComputeQueue`가 compute command buffer·fence·timestamp·완료 세마포어를 관리하며, 그래픽스 main 패스(`ScenePass` set 3)가 gain 이미지를 소비한다. `--async-compute on`이면 전용 compute 큐, off/미지원이면 그래픽스 큐로 제출한다. 로그/JSON에는 `computeCpu`, `compute`, `queueWait`, `computeQueueActive`, `computeDispatches`가 기록된다.

## 5-C4 GPU 컬링·비동기 간접 인수

`IndirectGpuWriter`는 GPU 컬링 경로에서 `IndirectCullSource`를 프레임 슬롯 storage buffer에 올리고 `indirect_cull.comp`으로 프러스텀 컬링·순서 보존 compaction을 수행한다. 결과는 소스 인덱스별 간접 인수(단독 GPU cull), 다중 간접 구간별 compacted 인수, draw별 `IndirectObjectRecord`, visible count로 작성된다. 기본 경로는 `AsyncComputeQueue` encoder에 기록하고 CPU fence 대기·readback을 하지 않으며, `--indirect-verify on`일 때만 동기 제출·fence 대기 후 CPU 결과와 비교한다. GPU 컬링은 `ScenePass`가 전체 월드 오브젝트를 순회하며 GPU 작성 간접 인수로 그린다. 5-C5 GPU 컬링 부채 해소에서 `local_size_x=64` workgroup 3단계 dispatch(블록 집계→구간 prefix scan→출력 압축)로 병렬화했고, 단독 GPU cull 경로도 같은 셰이더를 쓴다.

## 5-C5 다중 간접 드로우 배치

`IndirectGpuWriter`는 다중 간접 경로에서 소스를 (pipeline kind, mesh, material set) 키로 안정 정렬해 연속 구간으로 나누고, `indirect_cull.comp`이 구간별 순서 보존 compaction으로 간접 인수·`IndirectObjectRecord`·구간 visible count를 프레임 슬롯 storage buffer에 작성한다. `ScenePass`는 구간마다 `drawIndirectCount`/`drawIndexedIndirectCount`를 제출하고, push constant에는 세그먼트 레코드 기준 인덱스만 넘긴다. `scene_indirect.*`/`scene_pertexture_indirect.*` 셰이더는 `gl_DrawIDARB`(SPIR-V `DrawIndex`)로 set 4 storage buffer의 오브젝트 레코드를 읽는다. `--bindless off`에서는 material set이 바뀔 때마다 구간이 나뉘며, `--multi-indirect off`는 기존 5-B/5-C4 경로를 쓴다. 5-C6에서 GPU cull dispatch 범위를 `kIndirectMultiSegmentChunk`(32,768 소스) 단위 구간으로 나누고, writer 슬롯 버퍼 통계를 `indirectBuffers/Bytes/Allocations`와 stress 메모리 추적에 포함했다. 5-C5 GPU 컬링 부채 해소에서 `indirect_cull.comp`을 `kIndirectCullWorkgroupSize=64` workgroup 3단계 dispatch(블록 집계→구간 prefix scan→출력 압축)로 바꿔 100k compute 병목을 해소했다.

## 5-C6 측정·기본값

5-C6 측정 결과는 `docs/benchmarks/phase5/phase5-c6.md`에 기록한다. `indirect`, `gpuCull`, `multiIndirect`, `asyncCompute`, `transferQueue`, `indirectVerify`는 모두 기본 off(opt-in)로 유지한다. GPU cull/multi 슬롯은 4개 레인 기준 36버퍼·190,840,896B(182.0MiB)이며, 5-C5 GPU 컬링 부채 해소 workgroup 병렬화 후 100k compute는 2.53ms(gpu cull multi)·10.08ms(gpu cull 단독)로 내려왔다. 다만 182.0MiB 슬롯 메모리와 저부하 비용 때문에 기본값은 opt-in을 유지하고, 5-C6에서 확인한 5-C5 GPU 컬링 부채는 해소됐다.

## 5-D1·5-D2 IBL 환경 조명과 시점 의존 반사

`IBLProbe`는 Renderer 생성 시 persistent 이미지(irradiance cubemap 32²·1밉, pre-filtered cubemap 128²·5밉, BRDF LUT 512², 모두 `Storage | Sampled` RGBA32F)와 set 5 `sceneSet`, cubemap skybox용 `skySet`, 세 compute 파이프라인만 만든다. 픽셀 데이터의 CPU 적분과 `submit + waitFence` 동기 업로드는 5-D3에서 제거했다. 대신 첫 프레임 그래프가 `iblIrradiance`·`iblPrefilter`·`iblBrdf` 패스를 `Undefined → StorageWrite → Sampled` 배리어와 함께 기록해 persistent 자원에 1회 쓰고, 이후 프레임은 `Sampled`로 가져와 생성 패스 없이 읽는다. `--ibl off`는 같은 경로로 1x1 zero cubemap·zero BRDF LUT에 0을 기록하고 `maxPrefilterLod = 0`을 바인딩해 IBL 기여를 0으로 만든다. 절차적 환경 큐브맵의 태양 성분은 제거됐고, 금속 표면의 태양 하이라이트는 방향광 GGX 스페큘러만 담당한다.

`ScenePass`는 매 프레임 `FrameUniforms::cameraPosition.xyz`에 월드 카메라 위치를, `.w`에 `IBLProbe::maxPrefilterLod()`(기본 5밉 → 4.0, `--ibl off` → 0.0)를 기록한다. 프래그먼트 셰이더는 표면의 월드 위치·노멀과 이 카메라 위치로 `V`와 `R = reflect(-V, N)`를 계산해 irradiance diffuse, pre-filtered specular(roughness × `cameraPosition.w`), BRDF LUT를 샘플링한다. 첫 프레임에 한 번 구운 큐브맵은 다시 굽지 않으므로 카메라가 움직일 때 반사 방향과 하이라이트가 매 프레임 갱신된다.

`EnvironmentPass`의 sky는 `SkyboxMode::Procedural`(절차적 하늘), `Cubemap`(pre-filtered cubemap), `Off`(sky 패스 미선언) 중 하나를 그린다. 시작값은 `--skybox procedural|cubemap|off`(기본 `cubemap`)이고 `2` 키로 바꾼다. `--skybox procedural`은 배경 하늘 경로만 바꾸며 재질의 set 5 IBL 반사는 그대로 유지한다. 상세 절차는 [scene-pass.md](../03-pipeline/passes/scene-pass.md) §8.2와 [environment-pass.md](../03-pipeline/passes/environment-pass.md) §2에 있다.

## 5-D4 HDR 후처리 패스

`--postprocess on`(기본 on)이면 `Renderer`는 후처리용 HDR 중간 형식 `R32G32B32A32Sfloat`(`kHdrColorFormat`)을 씬 대상으로 사용한다. sky·scene·grid는 `hdrScene` transient 버퍼에 쓰고, 후처리 체인이 이를 샘플링한다. `PostProcessPass`는 `postprocess.vert`와 bloom 추출·가우시안 blur·ACES tonemap fragment 셰이더 3종으로 만든 graphics 파이프라인 3종, Linear/ClampToEdge sampler, frame slot별 descriptor set을 소유한다.

그래프에는 `bloomExtract`(full-res `hdrScene` → half-res bright 추출), `bloomBlurH`/`bloomBlurV`(separable 9-tap Gaussian), `tonemap`(`hdrScene` + `bloomBlur` → exposure·ACES tonemap·clamp [0,1] → swapchain 색 부착물) 패스가 선언된다. 중간 텍스처는 모두 그래프 transient 자원이며, 그래프가 `ColorAttachment → Sampled` 배리어를 계획한다. `tonemap`은 swapchain 색 부착물에 최종 `PresentSrc` layout으로 쓰고, 출력 sRGB 부착물의 하드웨어 변환으로 linear→sRGB 변환을 한 번만 수행한다. `PostProcessPass`는 매 프레임 그래프 콜백에서 받은 transient 뷰로 frame-slot descriptor set을 갱신한다.

후처리 off이면 기존 경로(swapchain 직접 그리기 또는 LDR offscreen `sceneColor` + `CopyPass`)를 유지한다. `--exposure X`는 tonemap 패스의 노출값이며 기본값은 1.0이다. `needsChannelSwap()`은 8비트 RGBA offscreen raw copy에서만 R/B 스왑을 켜고 HDR 중간 버퍼에는 스왑을 적용하지 않는다.
