# ScenePass 상세

이 문서는 `ScenePass`가 그래프 안에서 어떤 자원을 쓰고, 어떤 파이프라인과 descriptor set을 준비하며, GPU 컬링·다중 간접·간접·다중 드로우·인스턴스·일반 경로를 어떻게 우선순위로 나누어 기록하는지 설명합니다.

그래프 전체 구조는 [../render-graph.md](../render-graph.md), 배칭과 업로드 흐름은 [../batching-instancing.md](../batching-instancing.md)를 함께 보세요.
바인드리스/간접 드로우/GPU 컬링 전체 아키텍처는 [../../02-components/bindless-indirect.md](../../02-components/bindless-indirect.md)에 정리되어 있습니다.

---

## 1. ScenePass의 역할

`ScenePass`는 이번 프레임에 보이는 오브젝트를 색 부착물과 깊이 부착물에 그리는 메인 패스입니다.
현재 다음 그리기 경로를 우선순위에 따라 사용합니다.

- **다중 간접 경로**: GPU가 작성한 구간별 간접 인수와 `IndirectObjectRecord`를 사용해 `drawIndirectCount`/`drawIndexedIndirectCount`로 기록합니다 (5-C5~C6).
- **GPU 컬링 경로**: GPU compute가 작성한 단독 간접 인수와 visible 목록을 소비합니다 (5-C4~C6).
- **간접 경로**: `IndirectDrawPath`가 visible 목록에서 만든 GPU 간접 버퍼를 읽어 오브젝트마다 `drawIndirect`/`drawIndexedIndirect`로 기록합니다 (5-B2).
- **다중 드로우 경로**: `DrawList`의 연속된 같은 mesh·재질 구간을 RHI `drawMulti`/`drawMultiIndexed` 번들 하나로 기록합니다 (5-A3).
- **인스턴스 경로**: `BatchList`의 배치 하나를 instanced draw 하나로 기록합니다.
- **일반 경로**: 위 경로를 쓸 수 없을 때 `DrawList`의 `SceneProxy`를 하나씩 돌며 draw를 기록합니다.

선택 우선순위는 다중 간접 → GPU 컬링 → 간접 → 다중 드로우 → 인스턴스 → 일반이며,
뒤 경로는 앞 경로가 준비되지 않았을 때 폴백으로 남습니다. 모든 경로는 같은 셰이더 쌍을 공유합니다.
bindless on은 `scene.vert` / `scene_instanced.vert` + `scene.frag`, bindless off는
`scene_pertexture.vert` / `scene_pertexture_instanced.vert` + `scene_pertexture.frag`입니다 (5-A4).
그림자·재질·조명 계산은 프래그먼트 셰이더 한 곳에 모여 있습니다.

---

## 2. 그래프 선언과 자원 접근

`ScenePass::declare()`는 그래프에 `scene` 패스를 추가합니다.

| 구분 | 자원 | usage | 조건 |
|---|---|---|---|
| 읽기 | `shadowMap` | `Sampled` | 그림자가 켜져 그래프에 그림자 맵이 있을 때만 |
| 읽기 | `iblIrradiance`·`iblPrefiltered`·`iblBrdfLut` | `Sampled` | IBL이 준비되어 있을 때 (5-D3) |
| 쓰기 | `sceneTarget` | `ColorAttachment` | 항상 |
| 쓰기 | `depth` | `DepthWrite` | 항상 |

여기서 `sceneTarget`은 멀티패스면 transient `sceneColor`, 직접 그리기면 swapchain `color`입니다.
색·깊이 부착물의 최종 layout, `Load`/`Clear` 선택, `storeDepth`는 `Renderer::buildGraph()`가 `RenderPassDesc`를 만들어 콜백에 넘깁니다.

프레임 공통 uniform, bindless base color 텍스처·재질 배열(또는 per-texture set layout·pool), 그림자 파라미터 descriptor는 `Renderer`나 `BindlessMaterialSet`이 오래 소유하는 persistent 자원입니다.
그래서 그래프의 읽기·쓰기 선언에는 넣지 않습니다. 다만 5-D3부터 세 IBL **이미지**는 GPU IBL 생성 패스의 layout 전이와 순서 보장이 필요하므로 `Sampled` 읽기로 선언합니다.
그래프가 관리하는 것은 프레임 안에서 layout 전이가 필요한 부착물 이미지, 그림자 맵, IBL 자원입니다.
`ScenePassResources`는 프레임 안에서만 빌려 쓰는 `InstanceUploadView`와 간접 경로용
`indirectReady`·`indirectDraw`·`indirectIndexedDraw` 뷰를 함께 넘깁니다 (5-B2).

---

## 3. descriptor set과 push constant

ScenePass는 set 0~5를 사용합니다. set 3은 후처리 gain, set 4는 다중 간접 draw 오브젝트 레코드, set 5는 IBL 환경 샘플러입니다.

| set | binding | 자원 | 크기·형식 | 갱신 시점 |
|---|---|---|---|---|
| 0 | 0 | `FrameUniforms` uniform buffer | 256바이트 | 슬롯마다 descriptor는 생성 시 1회 기록, 내용은 프레임마다 memcpy |
| 1 | 0 | `baseColorTextures[64]` (on) / `baseColorTexture` (off) | combined image sampler 배열 또는 단일 sampler | on: 생성 시 64슬롯 fallback 기록, 텍스처 업로드·해제 시 해당 슬롯 갱신. off: 텍스처 업로드 시 set 발급·기록 |
| 1 | 1 | `MaterialBuffer` (`materials[64]`, on 전용) | uniform buffer | 슬롯마다 descriptor는 생성 시 1회 기록, 재질 uniform 내용은 프레임마다 갱신 |
| 2 | 0 | `ShadowParams` uniform buffer | 112바이트 | 슬롯마다 descriptor는 생성 시 1회 기록, 내용은 프레임마다 memcpy |
| 2 | 1 | `uShadowMap` 비교 샘플러 | `sampler2DShadow` | Renderer 생성 시 1회 기록 |
| 3 | 0 | `uPostProcessGain` sampled image (5-C3) | `sampler2D` | ComputePass가 슬롯마다 생성 시 1회 기록 |
| 4 | 0 | 오브젝트 레코드 storage buffer (다중 간접 경로 전용, 5-C5) | storage buffer | 다중 간접 슬롯 준비 시 기록, 프레임 기록 중 갱신 없음 |
| 5 | 0 | `uIrradianceMap` cubemap (5-D1) | `samplerCube` | 첫 프레임 GPU IBL 패스가 1회 기록 (5-D3), 프레임 중 갱신 없음 |
| 5 | 1 | `uPrefilteredMap` cubemap (5-D1) | `samplerCube` | 같음 |
| 5 | 2 | `uBrdfLut` 2D LUT (5-D1) | `sampler2D` | 같음 |

set 0과 set 1은 프레임 레인마다 하나씩 쓰도록 `kFrameUniformSlots = 16`개 슬롯을 둡니다.
descriptor set은 슬롯마다 생성 시 한 번만 기록하고, 프레임 기록 중에는 해당 슬롯의 상시 매핑 메모리에 `FrameUniforms`와 `MaterialData`를 복사합니다.
set 1의 텍스처 배열은 생성 직후 64개 슬롯을 모두 1x1 흰색 fallback 텍스처로 채웁니다.
텍스처 업로드·해제는 미사용 슬롯만 갱신합니다(인덱스 0은 fallback 텍스처, 업로드된 텍스처는 1부터 할당).
재질 슬롯은 레인 로컬 배열의 0번 fallback과 최대 63개 사용자 슬롯이며, `beginFrame()`이 이전
프레임의 사용자 슬롯을 초기화합니다. 힙 재할당은 없습니다.
slot은 `context.frameIndex % 16`으로 고릅니다.
같은 슬롯을 다시 쓰는 시점에는 그 레인의 이전 제출이 fence로 끝나 있으므로 in-flight 제출과 경쟁하지 않습니다.
bindless off에서는 set 1이 텍스처별 단일 sampler set로 바뀌고, 텍스처 핸들이 바뀔 때마다
bind 캐시를 갱신합니다. 텍스처가 없으면 1x1 흰색 fallback set을 bind합니다.

`FrameUniforms`의 256바이트 배치는 다음과 같습니다.

| 필드 | 바이트 | 내용 |
|---|---:|---|
| `view` | 64 | 월드→뷰 행렬 |
| `projection` | 64 | 뷰→clip 행렬 |
| `viewProjection` | 64 | projection × view |
| `lightDirection` | 16 | xyz는 뷰 공간 표면→광원 방향, w는 예약 |
| `lightColor` | 16 | rgb는 선형 광원 색 × 세기, w는 예약 |
| `cameraPosition` | 16 | xyz는 월드 공간 카메라 위치, w는 IBL pre-filtered 최대 LOD (5-D2) |
| `ambient` | 16 | rgb는 선형 ambient, w는 offscreen R/B 스왑 플래그 |

`lightDirection`은 엔진이 월드 공간 방향을 `view`의 회전으로 뷰 공간으로 옮긴 값입니다.
`lightColor`가 모두 0이면 셰이더는 직접광을 끄고 ambient만 적용합니다.
`ambient.w`는 현재 대상 색 형식이 `FrameContext::colorFormat`과 다를 때, 즉 offscreen RGBA에 그릴 때 1.0이 됩니다.

`cameraPosition.w`는 `makeFrameUniforms()`에서 0으로 두고 `ScenePass::record()`가 `resources.iblMaxLod`로 덮어씁니다 (5-D2).
`iblMaxLod`는 `IBLProbe`가 만든 pre-filtered cubemap 밉 수에서 파생한 값입니다(기본 5밉 = 4.0, `--ibl off`의 1밉 zero cubemap = 0.0).
프래그먼트 셰이더는 이 값을 roughness LOD 상한 `max(frame.uCameraPosition.w, 0.0)`으로 씁니다.
IBL 큐브맵·BRDF LUT·descriptor set은 Renderer 생성 시 한 번만 만들고 픽셀 데이터는 첫 프레임 GPU IBL 패스가 한 번 기록하며, IBL과 관련해 프레임마다 바뀌는 것은 카메라 위치(`cameraPosition.xyz`)와 이 LOD 상한뿐입니다.

bindless on의 push constant는 `ObjectPushConstants` 80바이트입니다.

| 필드 | 바이트 | 일반 경로 | 인스턴스 경로 |
|---|---:|---|---|
| `transform` | 64 | 오브젝트 모델 행렬 또는 Clip 변환 | 사용하지 않고 0 행렬을 넣음 |
| `indices` | 16 | uvec4: x=textureIndex, y=materialIndex, z=공간(0=World, 1=Clip), w=0 | 배치 공통 인덱스 |

bindless off는 `PerTextureObjectPushConstants` 96바이트를 씁니다.
`transform` 64바이트 뒤에 `color` vec4(16), `params` vec4(16)가 이어지며
`params = {useTexture, metallic, roughness, space}`입니다.

bindless on은 색·metallic·roughness·useTexture를 set 1의 재질 uniform 배열에서 읽고,
off는 push constant에서 읽습니다. 인스턴스 경로에서도 접근 방식은 같으며, 변환은 정점 속성에서 읽습니다.

### 3.1 텍스처가 없거나 아직 로딩 중일 때

ScenePass는 텍스처 핸들이 무효이거나 `TextureRegistry::find()`가 nullptr이면 bindless on에서는
fallback 텍스처 인덱스(0)를 재질 키에 넣고 `useTexture = 0`으로 material UBO를 기록하며,
off에서는 fallback 흰색 텍스처의 per-texture set을 bind하고 `useTexture = 0`을 push constant에 씁니다.
두 경우 모두 프래그먼트 셰이더는 텍스처를 샘플링하지 않고 색만 사용합니다.
그래서 예약만 된 텍스처 슬롯이나 단색 오브젝트도 같은 파이프라인으로 그릴 수 있습니다.


---

## 4. 파이프라인 캐시와 셰이더 계약

### 4.1 PipelineKey

ScenePass는 파이프라인을 다음 키로 캐시합니다.

```text
PipelineKey = { kind, colorFormat, depthFormat, depthEnabled }
```

`kind`는 네 가지입니다.

| kind | 정점 입력 | draw 방식 |
|---|---|---|
| `UnitTriangle` | binding 0, `MeshVertex` 3속성 | `draw(3, 1)` 또는 `drawIndirect` |
| `IndexedMesh` | binding 0, 업로드 메시 3속성 | `drawIndexed`·`draw` 또는 `drawIndexedIndirect` |
| `InstancedUnitTriangle` | binding 0 정점 + binding 1 인스턴스 | `draw(3, instanceCount, firstInstance)` |
| `InstancedIndexedMesh` | binding 0 정점 + binding 1 인스턴스 | `drawIndexed` 또는 `draw(..., instanceCount, ..., firstInstance)` |

색 형식은 swapchain 형식과 offscreen 회피 형식 최대 두 가지입니다.
두 형식이 다르고 인스턴스 셰이더도 있으면 파이프라인은 4종 × 2형식 = 8개가 만들어집니다.
기본 설정의 `pipelines=8` 통계가 이 값입니다.
렌더 패스의 실제 `target.colorFormat`으로 캐시에서 고르기만 하므로 프레임 중 생성은 0이어야 합니다.

파이프라인 상태는 다음과 같습니다.

- 래스터라이저: 컬링 없음, front face counter-clockwise
- 깊이: `depthEnabled`에 따라 테스트·쓰기를 함께 켜거나 끔, compare op `Less`
- 블렌딩: 없음
- descriptor set layout: set 0 frame uniform, set 1 bindless texture/material arrays 또는 단일 per-texture sampler, set 2 shadow, set 3 post-process gain, set 4 object record buffer(다중 간접), set 5 IBL
- push constant: vertex+fragment, offset 0, bindless on 80바이트 / off 96바이트

### 4.2 SPIR-V 계약 검증

ScenePass 생성자는 파이프라인을 만들기 전에 `scene_shader_contract`로 셰이더 인터페이스를 검사합니다.
외부 리플렉션 라이브러리 없이 SPIR-V 명령을 직접 읽어 다음을 확인합니다.

정점 셰이더:

- entry point가 vertex model인지
- 입력 location 0=vec3, 1=vec2, 2=vec3인지 (인스턴스 셰이더는 3~7 각각 vec4도 추가)
- 그 밖의 예상하지 않은 입력이 없는지
- push constant 블록 크기가 bindless on 80바이트 / off 96바이트인지
- frame uniform 블록이 set 0, binding 0에 있고 크기가 256바이트인지

프래그먼트 셰이더:

- entry point가 fragment model인지
- bindless on은 base color 샘플러 배열(64)이 set 1, binding 0에 있고 `MaterialBuffer` uniform이 set 1, binding 1에 2048바이트로 있는지
- bindless off는 단일 sampler2D가 set 1, binding 0에 있고 `MaterialBuffer`가 없는지
- `ShadowParams` uniform이 set 2, binding 0에 있고 크기가 112바이트인지
- 그림자 맵 샘플러가 set 2, binding 1에 있는지
- IBL 샘플러 세 개(`uIrradianceMap`, `uPrefilteredMap`, `uBrdfLut`)가 set 5, binding 0/1/2에 있는지 (5-D1)
- 그 밖의 예상하지 않은 샘플러가 없는지

어긋나면 첫 불일치를 오류 로그로 남기고 assert로 시작 단계에서 실패합니다.
셰이더와 C++ layout 상수가 조용히 어긋난 채 그려지는 일을 막기 위한 장치입니다.

---

## 5. record 공통 준비

`ScenePass::record()`는 먼저 `beginRenderPass(target)`를 기록합니다.
`target`에는 색·깊이 부착물, 크기, 부착물 형식, clear 값, `Load`/`Store` 정책, 최종 layout이 들어 있습니다.

그다음 프레임 공통 uniform을 슬롯에 복사합니다.

```cpp
const std::size_t frameSlot = context.frameIndex % kFrameUniformSlots;
if (bindless) {
    resources.materials->beginFrame(frameSlot); // 레인 로컬 재질 슬롯 초기화
}
const rhi::DescriptorSet materialSet =
    bindless ? resources.materials->setForSlot(frameSlot) : rhi::DescriptorSet{};
FrameUniforms frameUniforms = makeFrameUniforms(context);
frameUniforms.ambient.w = (target.colorFormat != context.colorFormat) ? 1.0f : 0.0f;
frameUniforms.cameraPosition.w = resources.iblMaxLod;
std::memcpy(frameUniformMapped_[frameSlot], &frameUniforms, sizeof(frameUniforms));
```

`target.colorFormat != context.colorFormat`이면 offscreen에 그리는 중입니다.
이 플래그는 프래그먼트 셰이더가 출력 채널 R/B를 바꿀지 결정합니다.

`cameraPosition.w`는 예약 필드가 아니라 IBL의 roughness LOD 상한입니다.
`Renderer::makeScenePassResources()`가 `iblProbe_.maxPrefilterLod()`를 `ScenePassResources::iblMaxLod`로 넘기고 `ScenePass::record()`가 uniform에 복사합니다 (5-D2).

그리고 다음 우선순위로 그리기 경로를 고릅니다 (`ScenePass::record`).

1. `resources.multiIndirectReady && !resources.multiSegments.empty()`이면 **다중 간접 경로** `recordMultiIndirect`를 기록합니다 (5-C5).
2. 그렇지 않고 `resources.gpuCullReady && !resources.gpuCullObjects.empty()`이면 **GPU 컬링 경로** `recordGpuCull`을 기록합니다 (5-C4).
3. 그렇지 않고 `context.indirect && resources.indirectReady`이면 **간접 경로** `recordPerObject(..., indirect=true)`를 기록합니다 (5-B2).
4. 그렇지 않고 `context.multiDraw`이면 **다중 드로우 경로** `recordMultiDraw`를 기록합니다 (5-A3).
5. 그렇지 않고 인스턴스 배치가 준비되어 있으면 **인스턴스 경로** `recordInstanced`를 기록합니다 (4-D3).
6. 나머지는 **일반 경로** `recordPerObject(..., indirect=false)`로 폴백합니다.

앞 경로가 준비되지 않았거나 업로드가 실패하면 다음 경로로 내려갑니다.
간접 경로의 `indirectReady`와 GPU 제출 뷰는 `Renderer::record()`가 먼저 호출한
`IndirectDrawPath::prepare()`가 채웁니다. 오브젝트가 있거나 인스턴스 경로를 쓸 때만 viewport와 scissor를 설정하고, 목록이 비어 있으면 clear만 하고 draw는 기록하지 않습니다.
swapchain 이미지 내용은 acquire마다 보장되지 않으므로 빈 씬도 최소한 clear는 해야 합니다.

---

## 6. 일반 경로와 간접 경로

일반 경로와 간접 경로는 `ScenePass::recordPerObject(..., indirect)` 하나를 공유하며
다음 순서로 `DrawList`의 포인터를 순회합니다.

1. 오브젝트의 `mesh` 핸들로 `MeshRegistry::find()`를 조회합니다.
2. 오브젝트의 `texture` 핸들로 `TextureRegistry::find()`를 조회합니다.
3. 메시가 있으면 `IndexedMesh` 파이프라인, 없으면 `UnitTriangle` 파이프라인을 고릅니다.
4. 파이프라인이 바뀌면 `setPipeline()`을 기록하고 set 0·set 1·set 2·set 3·set 5·정점 버퍼 캐시를 초기화합니다.
5. 파이프라인마다 set 0, set 1, set 2, set 3, set 5를 한 번씩 bind합니다.
6. 메시가 바뀌면 정점 버퍼 binding 0을, 인덱스 메시면 인덱스 버퍼도 묶습니다.
7. 오브젝트 재질을 `MaterialKey`로 `BindlessMaterialSet::intern()`에 등록해 텍스처·재질 인덱스를 얻습니다.
8. push constant에 모델 행렬과 texture/material/공간 인덱스를 기록합니다.
9. `indirect=false`면 메시 있으면 `drawIndexed(indexCount, 1, ...)` 또는 `draw(vertexCount, 1, ...)`, 메시 없으면 `draw(3, 1, 0, 0)`을 기록합니다. `indirect=true`면 메시 종류에 맞는 간접 뷰에서 `drawIndexedIndirect` 또는 `drawIndirect`를 `drawCount = 1`로 기록합니다.

`SceneProxy`가 World 공간이면 `transform = object.model`, `indices.z = 0`입니다.
셰이더는 `viewProjection * transform * position`으로 최종 clip 위치를 만듭니다.
Clip 공간 회귀 모드면 `indices.z = 1`이고, 셰이더는 프레임 행렬을 곱하지 않고 `transform` 결과를 그대로 clip 좌표로 씁니다.
그래서 `--scene objects` 10만 삼각형 모드가 Phase 1과 같은 경로를 유지합니다.

`ScenePassStats`는 이번 호출에서 기록한 `draws`, `subDraws`, `vertices`, `instances`,
`materialBinds`, `frameSetBinds`, `descriptorBinds`, `pipelineCreations`, `indirectDraws`를 남깁니다.
`draws`는 RHI draw 엔트리 수이고, `drawMulti` 번들은 1로 셉니다. `subDraws`는 번들 안의 실제
개별 draw 수입니다 (5-A3). `vertices`와 `instances`는 제출한 정점/인덱스 수와 인스턴스 수입니다.
`materialBinds`는 set 1을 bind한 횟수이고, bindless on은 파이프라인이 바뀔 때만, off는
텍스처 descriptor set이 바뀔 때마다 다시 bind합니다. `descriptorBinds`는 frame·shadow·
post-process gain·IBL·set 1과 다중 간접 오브젝트 레코드 set을 모두 합친 `bindDescriptorSet` 횟수입니다 (5-A4, 5-C5).
`frameSetBinds`는 파이프라인이 바뀐 뒤 set 0을 다시 bind한 횟수입니다.
`pipelineCreations`는 record 시작 시점과 끝 시점의 누적 생성 수 차이이며 0이어야 합니다.
`indirectDraws`는 간접 경로가 `drawIndirect`/`drawIndexedIndirect`로 기록한 draw 수입니다 (5-B2).

`recordMultiDraw`는 bindless on/off를 한 함수에서 처리합니다. `PipelineBindingState`로
bind 캐시를 공유하고, 같은 pipeline·vertex/index buffer 구간만 `recordMultiDrawBatch`
helper로 묶어 indexed/non-indexed 명령 벡터와 통계를 기록합니다. bindless off에서는 같은
set 1 descriptor set이 연속인 구간만 묶고, 텍스처가 바뀌면 번들을 나눠 draw 사이에
set을 변경하지 않습니다.

### 6.1 정점 입력 배치

| 경로 | binding 0 stride | attribute |
|---|---:|---|
| 단위 삼각형 | `sizeof(MeshVertex)` | location 0 offset 0 vec3, 1 offset 12 vec2, 2 offset 20 vec3 |
| 업로드 메시 | `kCpuVertexStride = 32` | location 0 offset 0 vec3, 1 offset 12 vec2, 2 offset 20 vec3 |

단위 삼각형은 위치 `(-0.5,-0.5,0)`, `(0.5,-0.5,0)`, `(0,0.5,0)`이고 노멀은 +Z입니다.
공유 정점 버퍼 하나를 모든 단위 삼각형 draw에 씁니다.

### 6.2 간접 경로 (5-B2)

`Renderer`는 프레임을 기록하기 전에 `IndirectDrawPath::prepare(context, meshes)`를
호출합니다. 이 단계가 `context.drawList`의 월드 순서를 그대로 돌며 GPU 간접 인수를
준비합니다.

1. 인덱스 메시는 `indexCount`·`firstIndex`·`vertexOffset`을 담은 20바이트
   `IndirectIndexedDrawCommand`로 인덱스 CPU 버퍼에 넣습니다.
2. 비인덱스 메시는 `vertexCount`·`firstVertex`를 담은 16바이트 `IndirectDrawCommand`로
   비인덱스 CPU 버퍼에 넣습니다.
3. 메시를 찾지 못한 오브젝트는 단위 삼각형 `vertexCount = 3` 인수로 비인덱스 버퍼에 넣습니다.
4. 모든 인수는 `instanceCount = 1`, `firstInstance = 0`입니다.
5. CPU 계약 `IndirectBuffer`에 슬롯을 기록하고, `IndirectBufferUploader`가 해당 프레임
   슬롯의 바이트만 GPU `BufferUsage::Indirect` 버퍼로 복사해 `IndirectGpuView`를 만듭니다.

ScenePass는 우선순위 1에서 `recordPerObject(..., indirect=true)`를 실행합니다.
파이프라인·정점/인덱스 버퍼·재질·push constant를 일반 경로와 같은 bind 캐시 규칙으로
준비한 뒤, 오브젝트 종류에 맞는 간접 뷰를 고릅니다.

- 인덱스 메시면 `resources.indirectIndexedDraw`의 `byteOffset + indexedOrdinal * stride`에서
  `drawIndexedIndirect(buffer, offset, 1, stride)`를 기록하고 `indexedOrdinal`을 1 늘립니다.
- 비인덱스 메시나 메시 없는 오브젝트면 `resources.indirectDraw`의
  `byteOffset + plainOrdinal * stride`에서 `drawIndirect(buffer, offset, 1, stride)`를 기록하고
  `plainOrdinal`을 1 늘립니다.

push constant가 오브젝트마다 다르므로 간접 draw 하나가 `drawCount = 1`인 호출 하나입니다.
draw가 끝나면 일반 경로와 같은 `accountDraw`로 정점/인덱스와 인스턴스를 누적하고,
간접 기록마다 `indirectDraws`를 1 늘립니다. 기록이 끝나면 각 ordinal이 해당 뷰의
`count`와 같은지 assert로 확인합니다. `indirectReady`가 false이거나 인수 기록·업로드가
실패하면 ScenePass는 이 경로를 건너뛰고 다음 우선순위 경로로 내려갑니다.

---

## 7. 인스턴스 경로

인스턴스 경로는 다음 조건을 모두 만족할 때 선택됩니다.

- `context.batchList != nullptr`
- `resources.instanceUpload.valid()` (버퍼가 유효하고 count > 0)
- 업로드한 인스턴스 수가 `batchList->instanceCount()`와 같음
- 배치가 하나 이상 있음
- 현재 색 형식의 인스턴스 파이프라인 두 종류가 캐시에 있음

하나라도 어긋나면 일반 경로로 폴백합니다.
예를 들어 인스턴스 버퍼 할당·매핑이 실패하면 `InstanceUploadView`가 무효가 되고 per-object 경로로 그려집니다.

인스턴스 경로는 배치마다 다음을 기록합니다.

1. `batch.key.pipeline`이 `IndexedMesh`이면 `MeshRegistry`에서 메시를 찾습니다. 찾지 못하면 단위 삼각형으로 그립니다.
2. 메시가 있으면 `InstancedIndexedMesh`, 없으면 `InstancedUnitTriangle` 파이프라인을 고릅니다.
3. 파이프라인이 바뀌면 `setPipeline()` 후 bind 캐시를 초기화합니다.
4. set 0, set 1, set 2, set 3, set 5를 파이프라인당 한 번 bind합니다.
5. 정점 버퍼 binding 0에 메시 버퍼 또는 단위 삼각형 버퍼를 묶습니다.
6. 인스턴스 버퍼 binding 1에 이번 프레임 `instanceUpload.buffer`를 한 번 묶습니다.
7. 배치 재질을 `MaterialKey`로 등록해 텍스처·재질 인덱스를 얻습니다. 배치 키에 색이 포함되므로 색이 다른 오브젝트는 별도 배치입니다.
8. push constant에는 identity 행렬과 texture/material/공간 인덱스를 넣습니다.
9. draw 호출에 `batch.instanceCount`와 `batch.firstInstance`를 넘깁니다.

draw 호출은 `firstInstance`부터 `instanceCount`개 인스턴스를 그리라는 뜻입니다.
GPU는 binding 1의 stride 80바이트 버퍼에서 인스턴스마다 데이터를 읽습니다.

### 7.1 인스턴스 속성

인스턴스 파이프라인의 정점 입력은 binding 두 개입니다.

| binding | 입력 보폭 | stride | attribute |
|---|---|---|---|
| 0 | `Vertex` | 32 또는 `MeshVertex` | location 0~2 정점 위치·UV·노멀 |
| 1 | `Instance` | 80 | location 3~6 변환 행렬 네 열 vec4, location 7 색 vec4 |

`InstanceData`는 `Mat4`(64바이트) + `Vec4`(16바이트) = 80바이트이고 `alignas(16)`입니다.
`scene_instanced.vert`는 location 3~6을 `mat4(transform0, transform1, transform2, transform3)`의 열로 만듭니다.
bindless on에서 location 7(색)은 레이아웃 호환용으로 남아 있고 재질 uniform 배열의 색을 쓰며,
bindless off의 `scene_pertexture_instanced.vert`는 location 7 색과 push constant의 metallic·roughness를 씁니다.
그 뒤 계산은 일반 경로와 동일합니다.

---

## 8. 셰이더 내부 계산

### 8.1 정점 셰이더

bindless on은 `scene.vert`/`scene_instanced.vert` + `scene.frag`, off는
`scene_pertexture.vert`/`scene_pertexture_instanced.vert` + `scene_pertexture.frag`가 같은 출력을 만듭니다.

- `fragColor`: 오브젝트 또는 인스턴스 base color factor
- `fragTexCoord`: UV
- `fragUseTexture`: flat float, 텍스처 사용 여부
- `fragNormal`: 뷰 공간 노멀
- `fragViewPos`: 뷰 공간 위치
- `fragClipSpace`: flat float, Clip 공간 회귀 경로 여부
- `fragWorldPos`: 월드 공간 위치 (그림자 샘플링용)
- `fragWorldNormal`: 월드 공간 노멀 (normal offset용)

World 공간이면 `gl_Position = uViewProjection * worldPos`이고, Clip 공간이면 `gl_Position = worldPos`입니다.
노멀은 `transpose(inverse(mat3(transform)))`로 법선 변환을 하고, 뷰 공간 행렬은 `uView * transform`에서 계산합니다.

### 8.2 프래그먼트 셰이더

`scene.frag`(bindless on)는 다음 순서로 색을 계산합니다.

1. `materialBuffer.materials[indices.y]`에서 재질을 읽고 `baseColor = fragColor * baseColorFactor.rgb`에서 시작합니다. `material.params.z > 0.5`일 때 `baseColorTextures[indices.x]`를 곱합니다. sRGB 이미지는 하드웨어가 선형화하며 UV를 뒤집지 않습니다.
   bindless off의 `scene_pertexture.frag`는 같은 계산을 push constant의 `color`·`params`와 단일 `sampler2D baseColorTexture`로 수행합니다.
2. Clip 공간 경로(`fragClipSpace > 0.5`)면 조명 없이 `baseColor`를 그대로 출력하고 끝냅니다.
3. 재질 파라미터로 `metallic = material.params.x`와 `roughness = max(material.params.y, 0.04)`를 읽고, `F0 = mix(0.04, baseColor, metallic)`를 만듭니다.
4. `lightColor` 합이 0보다 크면 방향광을 계산합니다.
   - Lambert 확산: `baseColor * (1 - metallic) / PI * N·L * lightColor`
   - GGX specular: `D * G * F / (4 * N·V * N·L + 1e-5) * N·L * lightColor`
   - 그림자 계층이 켜져 있으면 `sampleShadow()` 결과를 직접광에 곱합니다.
5. 상수 ambient로 `baseColor * ambient.rgb`를 더합니다.
6. `evaluateIbl(fragWorldPos, fragWorldNormal, baseColor, metallic, roughness)`로 IBL 환경광을 더합니다 (5-D1, 5-D2).
   - `N = normalize(fragWorldNormal)`, `V = normalize(frame.uCameraPosition.xyz - fragWorldPos)`, `R = reflect(-V, N)`.
   - `irradiance = texture(uIrradianceMap, N).rgb`, `diffuse = baseColor * (1 - metallic) * irradiance`.
   - `F0 = mix(vec3(0.04), baseColor, metallic)`, `brdf = texture(uBrdfLut, vec2(clamp(N·V, 0, 1), clamp(roughness, 0, 1))).rg`.
   - `maxLod = max(frame.uCameraPosition.w, 0.0)`이고 `prefiltered = textureLod(uPrefilteredMap, R, roughness * maxLod).rgb`.
   - `specular = prefiltered * (F0 * brdf.x + brdf.y)`.
7. offscreen R/B 스왑 플래그가 켜져 있으면 출력 rgb를 뒤집어 BGR 순서로 바꿉니다.

카메라 월드 위치는 `Engine::recordFrame()`이 매 프레임 `inverse(view)`의 원점 변환으로 구해 `FrameContext::cameraPosition`에 넣고, `makeFrameUniforms()`가 `FrameUniforms::cameraPosition.xyz`로 옮깁니다.
표면 월드 위치·노멀은 정점 셰이더가 넘긴 `fragWorldPos`·`fragWorldNormal`입니다.
정적 환경 큐브맵은 다시 굽지 않으며, 카메라가 움직이면 `V`·`R`이 바뀌어 반사 방향과 하이라이트가 프레임마다 갱신됩니다.
네 프래그먼트 셰이더(`scene.frag`, `scene_indirect.frag`, `scene_pertexture.frag`, `scene_pertexture_indirect.frag`)가 같은 `evaluateIbl` 계산을 씁니다.
`--ibl off`에서는 1x1 zero cubemap·zero BRDF LUT와 `maxLod = 0`이 바인딩되어 IBL 기여가 0이 됩니다.
`--skybox procedural`은 배경 하늘 경로만 바꾸고 재질의 set 5 IBL 반사는 그대로 유지합니다.

그림자 샘플링은 월드 위치를 월드 노멀 방향으로 `normalOffset`만큼 옮긴 뒤 광원 clip 공간으로 변환합니다.
UV와 깊이가 그림자 맵 범위 밖이면 그림자가 아닌 유효 조명으로 봅니다.
3×3 PCF가 켜져 있으면 9개 텍셀 비교 샘플을 평균 내고, 꺼져 있으면 한 번만 비교 샘플합니다.

톤 매핑은 하지 않습니다.
swapchain이 sRGB 형식이므로 최종 출력 인코딩은 하드웨어가 맡습니다.

---

## 9. 한계와 확장 지점

현재 ScenePass의 한계는 다음과 같습니다.

- 재질은 base color factor, base color texture, metallic, roughness만 지원합니다. normal map·emissive·transparency·OIT는 없습니다.
- 재질에 따라 파이프라인 수는 늘지 않지만, 텍스처·재질 descriptor 배열은 각각 64슬롯으로 고정되어 있습니다. 재질은 fallback 1슬롯을 포함하므로 레인당 고유 재질 63개까지 담고 그 이상은 fallback으로 처리합니다.
- bindless off 경로는 per-texture descriptor pool 256개 set 상한과 96바이트 push constant를 씁니다.
- 그림자 샘플러는 `ShadowPass`가 만든 단일 방향광 맵 하나만 바라봅니다.
- 투명 오브젝트 정렬이나 별도 투명 패스가 없어 모두 불투명 경로로 그립니다.
- 인스턴스 경로는 ShadowPass가 아직 사용하지 않습니다. 그림자 패스는 여전히 오브젝트마다 draw를 기록합니다.

### 9.1 GPU 컬링·다중 간접 드로우 경로 (5-C4~C6)

`resources.gpuCullReady`가 참이면 ScenePass는 `resources.gpuCullObjects`를 순회하며 GPU compute가 작성한 소스별 간접 인수로 단독 GPU 컬링 draw를 기록합니다. GPU compute는 `IndirectGpuWriter`가 프레임 슬롯 storage buffer에 올린 `IndirectCullSource`와 `indirect_cull.comp`으로 프러스텀 컬링·순서 보존 compaction을 수행하며, 결과를 CPU로 읽지 않습니다. `--indirect-verify on`일 때만 동기 fence 대기·readback으로 CPU 결과와 비교합니다.

`resources.multiIndirectReady`가 참이면 ScenePass는 구간 목록을 돌며 `drawIndirectCount`/`drawIndexedIndirectCount`를 한 구간당 한 번 기록합니다. 구간 안의 draw 인수와 `IndirectObjectRecord`는 set 4 storage buffer에서 읽고, `scene_indirect.*`/`scene_pertexture_indirect.*` 정점 셰이더가 `gl_DrawIDARB`(SPIR-V `DrawIndex`)와 4바이트 `recordBase` push constant로 레코드를 고릅니다. bindless off에서는 구간마다 texture descriptor set을 한 번 bind하고, 구간 경계는 `IndirectGpuWriter`가 (pipeline kind, mesh, material set) 키로 만든 안정 정렬 순서를 따릅니다. 5-C6에서 `IndirectGpuWriter`가 구간을 32,768 소스 청크로 나눠 compute dispatch를 분할했고(`kIndirectMultiSegmentChunk`), 5-C5 GPU 컬링 부채 해소에서 각 구간을 64-lane workgroup 3단계 scan/compaction으로 병렬화해 100k GPU 컬링 compute 병목을 해소했습니다. 측정 결과는 [phase5-c6.md](../../../benchmarks/phase5/phase5-c6.md)에 있습니다.

---

## 10. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/renderer/passes/scene/scene_pass.hpp`](../../../../src/nxt/renderer/passes/scene/scene_pass.hpp) | 공개 API, `ScenePassResources`(간접 뷰 포함), `ScenePassStats`(`indirectDraws` 포함), 파이프라인 키 |
| [`src/nxt/renderer/passes/scene/scene_pass.cpp`](../../../../src/nxt/renderer/passes/scene/scene_pass.cpp) | 파이프라인 생성, 수명 관리, 그래프 선언 |
| [`src/nxt/renderer/passes/scene/scene_pass_record.cpp`](../../../../src/nxt/renderer/passes/scene/scene_pass_record.cpp) / [`scene_pass_internal.hpp`](../../../../src/nxt/renderer/passes/scene/scene_pass_internal.hpp) | 공유 per-object(일반·간접)·multiDraw·인스턴스·GPU cull·다중 간접 기록과 내부 공유 상수 |
| [`src/nxt/renderer/indirect/indirect_buffer.hpp`](../../../../src/nxt/renderer/indirect/indirect_buffer.hpp) / [`indirect_buffer.cpp`](../../../../src/nxt/renderer/indirect/indirect_buffer.cpp) | 간접 인수 CPU 계약과 GPU 업로더 (5-B1, 5-B2) |
| [`src/nxt/renderer/indirect/indirect_path.hpp`](../../../../src/nxt/renderer/indirect/indirect_path.hpp) / [`indirect_path.cpp`](../../../../src/nxt/renderer/indirect/indirect_path.cpp) | visible 목록 → 간접 인수 준비·GPU 업로드·통계 (5-B2) |
| [`src/nxt/renderer/indirect/indirect_gpu_writer.hpp`](../../../../src/nxt/renderer/indirect/indirect_gpu_writer.hpp) / [`indirect_gpu_writer.cpp`](../../../../src/nxt/renderer/indirect/indirect_gpu_writer.cpp) / [`indirect_gpu_writer_prepare.cpp`](../../../../src/nxt/renderer/indirect/indirect_gpu_writer_prepare.cpp) / [`indirect_gpu_writer_verify.cpp`](../../../../src/nxt/renderer/indirect/indirect_gpu_writer_verify.cpp) / [`indirect_gpu_writer_internal.hpp`](../../../../src/nxt/renderer/indirect/indirect_gpu_writer_internal.hpp) | GPU 컬링·다중 간접 슬롯 기록, CPU 준비, 동기 검증, 32,768 소스 청크 dispatch, 64-lane workgroup 3단계 scan/compaction, 슬롯 통계 (5-C4~5-C6, 5-C5 부채 해소) |
| [`shaders/compute/indirect_cull.comp`](../../../../shaders/compute/indirect_cull.comp) | GPU 프러스텀 컬링·shared memory exclusive scan 기반 순서 보존 compaction compute 셰이더 (5-C4~5-C6, 5-C5 부채 해소) |
| [`src/nxt/renderer/passes/frame_uniforms.hpp`](../../../../src/nxt/renderer/passes/frame_uniforms.hpp) | set 0 `FrameUniforms` 배치 |
| [`src/nxt/renderer/passes/scene/object_push_constants.hpp`](../../../../src/nxt/renderer/passes/scene/object_push_constants.hpp) | 80바이트 bindless / 96바이트 per-texture push constant 배치 |
| [`src/nxt/renderer/descriptor/material_set.hpp`](../../../../src/nxt/renderer/descriptor/material_set.hpp) / [`material_set.cpp`](../../../../src/nxt/renderer/descriptor/material_set.cpp) | set 1 bindless 텍스처·재질 배열과 재질 UBO |
| [`src/nxt/renderer/passes/scene/scene_shader_contract.cpp`](../../../../src/nxt/renderer/passes/scene/scene_shader_contract.cpp) | SPIR-V 계약 검증 |
| [`shaders/scene/scene.vert`](../../../../shaders/scene/scene.vert), [`shaders/scene/scene_instanced.vert`](../../../../shaders/scene/scene_instanced.vert) | 정점 변환과 인스턴스 속성 |
| [`shaders/scene/scene.frag`](../../../../shaders/scene/scene.frag) | bindless 재질·조명·그림자 계산과 채널 스왑 |
| [`shaders/scene/pertexture/scene_pertexture.vert`](../../../../shaders/scene/pertexture/scene_pertexture.vert), [`shaders/scene/pertexture/scene_pertexture_instanced.vert`](../../../../shaders/scene/pertexture/scene_pertexture_instanced.vert), [`shaders/scene/pertexture/scene_pertexture.frag`](../../../../shaders/scene/pertexture/scene_pertexture.frag) | per-texture 대체 셰이더 (5-A4) |
