# 배칭과 인스턴싱 시퀀스

이 문서는 컬링이 끝난 visible 목록이 어떻게 `BatchList`가 되고, `InstanceUploader`를 거쳐 GPU 인스턴스 버퍼가 되며, `ScenePass`가 배치 하나를 draw 하나로 기록하는지 순서대로 설명합니다.

전체 렌더링 흐름은 [rendering.md](rendering.md), ScenePass의 셰이더·descriptor 구성은 [passes/scene-pass.md](passes/scene-pass.md)를 보세요.

---

## 1. 전체 흐름

`features.instancing`이 켜져 있을 때 Engine과 Renderer는 다음 순서로 동작합니다.

```mermaid
sequenceDiagram
    participant E as Engine::recordFrame
    participant R as Renderer
    participant DL as DrawList
    participant BL as BatchList
    participant IU as InstanceUploader
    participant SP as ScenePass

    E->>R: cull(world, frustum, cullingEnabled, drawList)
    R-->>E: visible SceneProxy 포인터 목록
    E->>BL: buildBatches(drawList.objects(), batchList)
    BL-->>E: 배치 목록 + 연속 InstanceData 배열
    E->>E: FrameContext에 batchList 포인터 설정
    E->>R: record(encoder, context, world)
    R->>IU: upload(frameIndex, batchList.instances())
    IU-->>R: InstanceUploadView{buffer, offset, stride, count}
    R->>R: RenderGraph 선언·컴파일·실행
    R->>SP: ScenePass record(..., instanceUpload)
    SP->>SP: 배치마다 instanced draw 1개 기록
```

`features.instancing`이 꺼져 있으면 `buildBatches()`를 부르지 않고 `FrameContext::batchList`를 nullptr로 둡니다.
그 경우 `InstanceUploader::clearFrame()`만 호출되고 ScenePass는 일반 per-object 경로로 그립니다.

---

## 2. BatchList: visible 목록을 배치로 묶기

### 2.1 BatchKey

배치 키는 다음 필드를 가집니다.

| 필드 | 의미 |
|---|---|
| `mesh` | 그릴 GPU 메시 핸들. 무효면 단위 삼각형 경로 |
| `texture` | base color 텍스처 핸들 |
| `metallic` | 재질 금속성 |
| `roughness` | 재질 거칠기 |
| `space` | `ObjectSpace::World` 또는 `Clip` |
| `pipeline` | `UnitTriangle` 또는 `IndexedMesh` |

색(base color factor)은 키에 넣지 않습니다.
색은 인스턴스마다 다른 값이므로 `InstanceData::color`로 넘기고, 색만 다른 오브젝트는 같은 배치에 묶입니다.
반대로 메시·텍스처·metallic·roughness·공간·파이프라인 종류 중 하나라도 다르면 다른 배치가 됩니다.

`metallic`과 `roughness`는 비트 단위로 비교합니다.
`std::bit_cast<std::uint32_t>`로 비교하고 해시도 같은 비트를 섞어, `-0.0`이나 NaN 같은 값에서도 해시와 동등성 규칙이 어긋나지 않게 합니다.

### 2.2 두 번 훑기 알고리즘

`buildBatches(visible, output)`는 출력을 먼저 비우고 다음과 같이 두 번 훑습니다.

1. **첫 번째 훑기**: visible 순서대로 `BatchKey`를 만들어 해시 테이블에서 찾거나 새 배치를 추가합니다.
   - 배치를 처음 만나면 목록 끝에 추가하므로 배치 순서는 첫 등장 순서입니다.
   - 오브젝트마다 배치 인덱스를 `objectBatches_`에 기록하고 그 배치의 `instanceCount`를 1 늘립니다.
2. **배치 범위 배정**: 배치 순서대로 `firstInstance`를 연속 오프셋으로 정하고 전체 `instances_` 크기를 확보합니다.
3. **두 번째 훑기**: visible 순서대로 오브젝트를 다시 돌며 각 배치의 `cursors_` 위치에 `InstanceData`를 채웁니다.
   - 배치 안의 인스턴스 순서는 visible(월드) 순서를 유지합니다.

```text
visible: [A(mesh1, red), B(mesh2, blue), C(mesh1, green)]
batch 0: mesh1, 먼저 등장 A → [A, C]
batch 1: mesh2, 먼저 등장 B → [B]
instances: [A.transform, C.transform, B.transform]
```

배치 수·배치 순서·인스턴스 순서는 같은 입력에서 항상 결정적입니다.

### 2.3 InstanceData

```cpp
struct alignas(16) InstanceData {
    math::Mat4 transform{};
    math::Vec4 color{};
};
```

| 필드 | 바이트 | 내용 |
|---|---:|---|
| `transform` | 64 | World/Clip 공간 모델 행렬. 공간 구분은 `BatchKey::space`에 있음 |
| `color` | 16 | base color factor rgb. w는 1.0 |

크기는 80바이트이고 `static_assert`로 trivially copyable 여부까지 확인합니다.
이 80바이트가 그대로 GPU 인스턴스 버퍼의 stride가 됩니다.

### 2.4 재사용과 통계

`BatchList`는 Engine이 프레임 사이에 재사용합니다.
`clear()`는 vector 내용만 비우고 capacity를 유지하며, 해시 테이블은 stamp를 올려 이번 프레임에 쓴 슬롯만 유효한 것으로 구분합니다.
stamp가 0으로 돌아가면 테이블 슬롯의 stamp를 한 번 초기화합니다.

해시 테이블은 배치 수가 75%를 넘으면 두 배로 늘립니다.
그래서 프레임마다 배치 수가 비슷하면 할당이 반복되지 않습니다.

`medianInstancesPerDraw()`는 각 배치의 `instanceCount` 중앙값을 계산합니다.
`nth_element`를 쓰고, 짝수 개면 가운데 두 값의 평균입니다.
내부 스크래치 벡터를 재사용해 프레임마다 새로 할당하지 않습니다.
이 값은 `instancesPerDraw` 리포트 필드로 나옵니다.

### 2.5 불변식

- `batchCount() > 0`이면 모든 배치의 `instanceCount` 합은 visible 수와 같습니다.
- `instances().size()`도 visible 수와 같습니다.
- 어느 배치의 인스턴스 범위 `[firstInstance, firstInstance + instanceCount)`는 다른 배치와 겹치지 않습니다.
- visible이 비어 있으면 배치도 인스턴스도 없습니다.

---

## 3. InstanceUploader: 프레임 슬롯 인스턴스 버퍼

### 3.1 슬롯 구조

`InstanceUploader`는 `kInstanceUploadSlots = 16`개 슬롯을 가집니다.
프레임 레인 인덱스 `frameIndex`에 대해 `frameIndex % 16` 슬롯을 씁니다.

```text
frameIndex 0 → slot 0
frameIndex 1 → slot 1
...
frameIndex 16 → slot 0
```

`FrameLoop`은 `frame()` 시작에서 그 레인의 fence를 기다립니다.
그래서 같은 슬롯을 다시 쓰는 시점에는 이전 제출이 이미 GPU에서 끝났고, in-flight 제출의 인스턴스 데이터를 덮어쓰지 않습니다.

각 슬롯은 다음을 가집니다.

- `rhi::BufferAllocation allocation`: `Vertex` usage의 상시 매핑 버퍼
- `void* mapped`: 매핑 주소
- `std::uint32_t capacity`: 몇 개의 `InstanceData`를 담을 수 있는지

### 3.2 upload 흐름

`upload(frameIndex, instances)`는 다음 순서로 동작합니다.

1. 통계의 `uploadedBytes`·`uploadedInstances`를 0으로 초기화하고 `frameSlot`을 기록합니다.
2. 인스턴스 수가 0이면 빈 `InstanceUploadView`를 반환합니다.
3. 인스턴스 수가 `uint32` 최대값을 넘으면 로그를 남기고 실패합니다.
4. 슬롯 capacity가 부족하면 `planInstanceSlotCapacity()`로 다음 2의 거듭제곱 capacity를 정합니다.
   - 2의 거듭제곱이 32비트를 넘으면 요청 수를 그대로 씁니다.
   - 기존 슬롯 버퍼를 해제하고 `capacity × 80`바이트 버퍼를 새로 만들어 매핑합니다.
5. capacity가 충분하면 기존 버퍼를 그대로 씁니다.
6. `instances` 배열을 `slot.mapped`에 `memcpy`합니다.
7. 성공하면 `InstanceUploadView`를 반환합니다.

`InstanceUploadView`는 다음 필드를 가집니다.

| 필드 | 의미 |
|---|---|
| `buffer` | 슬롯 버퍼 핸들 |
| `offset` | 이번 프레임 데이터의 시작 바이트 오프셋. 현재 항상 0 |
| `stride` | `InstanceData` 크기 80바이트 |
| `count` | 올린 인스턴스 수 |

`valid()`는 버퍼가 유효하고 `count > 0`일 때만 true입니다.

### 3.3 초기 예약과 dzn 장치 손실 회피

`Renderer` 생성자는 `desc.instancingEnabled`가 켜져 있으면 `instanceUploader_.reserveAll(kInstanceUploadInitialCapacity)`로 16개 슬롯을 미리 잡습니다.
기본 capacity는 16개 인스턴스입니다.

WSLg의 dzn 드라이버에서 렌더 루프 중 처음 인스턴스 버퍼를 할당하면 장치를 잃는 사례가 있었기 때문입니다.
그래서 작은 크기라도 첫 프레임 전에 슬롯 버퍼를 미리 만들어 두고, 이후 capacity가 커질 때만 재할당합니다.

`reserveAll()`은 capacity가 부족한 슬롯만 해제·재할당하고 각 슬롯에 버퍼 생성과 매핑을 수행합니다.
할당이 실패하면 로그를 남기고 남은 슬롯은 그대로 둘 수 있습니다.

### 3.4 통계

`InstanceUploader::stats()`는 다음을 남깁니다.

| 필드 | 의미 |
|---|---|
| `uploadedBytes` | 이번 프레임에 CPU가 복사한 바이트 수 (`count × 80`) |
| `uploadedInstances` | 이번 프레임에 올린 인스턴스 수 |
| `frameSlot` | 이번 프레임이 쓴 슬롯 번호 |
| `bufferCount` | 현재 살아 있는 슬롯 버퍼 수. 초기 예약 후 보통 16 |
| `allocatedBytes` | 살아 있는 슬롯 버퍼의 총 바이트 수 |
| `allocationCount` | 버퍼를 (재)할당한 누적 횟수. 워밍업 뒤에는 늘어나지 않아야 함 |

`clearFrame(frameIndex)`는 업로드 없이 `uploadedBytes`·`uploadedInstances`를 0으로 만들고 현재 버퍼 할당 통계를 갱신합니다.

---

## 4. ScenePass 인스턴스 경로

### 4.1 선택 조건

`ScenePass::record()`는 다음을 모두 만족할 때 `recordInstanced()`를 호출합니다.

- `context.batchList != nullptr`
- `resources.instanceUpload.valid()`
- `resources.instanceUpload.count == context.batchList->instanceCount()`
- `context.batchList->batches()`가 비어 있지 않음
- 현재 `target.colorFormat`에 대한 인스턴스 파이프라인 두 종류가 캐시에 있음

업로드가 실패했거나 count가 어긋나면 `recordInstanced()`를 쓰지 않고 일반 per-object 경로로 폴백합니다.
이 폴백 덕분에 인스턴스 버퍼 문제가 화면 전체를 비우지 않습니다.

### 4.2 배치 하나를 draw 하나로 그리기

인스턴스 경로는 배치마다 다음을 기록합니다.

1. `batch.key.pipeline`이 `IndexedMesh`면 `MeshRegistry`에서 `batch.key.mesh`를 찾습니다.
   - 찾지 못하면 단위 삼각형 파이프라인으로 폴백합니다.
2. 메시가 있으면 `InstancedIndexedMesh`, 없으면 `InstancedUnitTriangle` 파이프라인을 고릅니다.
3. 파이프라인이 바뀌면 set pipeline을 기록하고 bind 캐시를 초기화합니다.
4. set 0(frame uniform)과 set 2(shadow), set 3(post-process gain), set 5(IBL)를 파이프라인당 한 번 bind합니다.
5. 정점 버퍼 binding 0에 메시 버퍼 또는 ScenePass의 단위 삼각형 버퍼를 묶습니다.
6. 인스턴스 버퍼 binding 1에 `resources.instanceUpload.buffer`를 한 번 묶습니다.
7. 배치의 texture descriptor set이 이전과 다르면 set 1을 bind합니다.
8. push constant에는 identity 행렬·흰색·배치의 `useTexture`·metallic·roughness·공간을 넣습니다.
9. draw 호출에 `batch.instanceCount`와 `batch.firstInstance`를 넘깁니다.

```cpp
if (entry->draw.indexed()) {
    encoder.drawIndexed(entry->draw.indexCount, instanceCount, entry->draw.firstIndex,
                        entry->draw.vertexOffset, firstInstance);
} else {
    encoder.draw(entry->draw.vertexCount, instanceCount, entry->draw.firstVertex, firstInstance);
}
```

메시가 없는 배치는 `encoder.draw(3, instanceCount, 0, firstInstance)`입니다.
배치당 draw는 정확히 하나이고 `ScenePassStats::draws`도 배치마다 1씩 증가합니다.
그래서 인스턴스 경로가 활성이고 visible 집합이 그대로면 씬 draw 수는 배치 수와 같습니다.

### 4.3 인스턴스 속성과 셰이더

인스턴스 파이프라인은 정점 입력 binding 두 개를 가집니다.

- binding 0: `VertexInputRate::Vertex`, stride 32 또는 `MeshVertex` 크기, location 0~2
- binding 1: `VertexInputRate::Instance`, stride 80, location 3~6 변환 행렬 네 열, location 7 색

`scene_instanced.vert`는 location 3~6을 받아 다음처럼 행렬을 만듭니다.

```glsl
mat4 instanceTransform = mat4(inTransform0, inTransform1, inTransform2, inTransform3);
```

`Mat4`가 column-major이므로 네 `vec4`가 그대로 행렬의 열이 됩니다.
그리고 `instanceTransform * vec4(inPosition, 1.0)`으로 위치를 변환하고, `inColor.rgb`를 `fragColor`로 넘깁니다.
그 뒤 프래그먼트 계산은 일반 경로와 같은 `scene.frag`를 공유합니다.

`firstInstance`는 Vulkan draw의 base instance로 전달되어 GPU가 binding 1의 `firstInstance + i`번째 인스턴스 데이터를 읽게 합니다.
인스턴스 버퍼 `offset`은 현재 0이므로 배치의 `firstInstance`가 곧 배열 시작 인덱스입니다.

---

## 5. 일반 경로와의 비교·폴백

`--instancing off`로 실행하면 Engine이 `buildBatches()`를 호출하지 않고 `FrameContext::batchList`를 nullptr로 둡니다.
그러면 `InstanceUploader::clearFrame()`만 실행되고 ScenePass는 `DrawList`를 하나씩 돌며 오브젝트마다 draw를 기록합니다.
같은 장면을 인스턴싱 on/off로 비교해 CPU 기록 시간과 draw 수 차이를 측정할 수 있습니다.

인스턴스 경로가 켜져 있어도 다음 경우에는 일반 경로로 폴백합니다.

- 인스턴스 버퍼 할당·매핑 실패로 `InstanceUploadView`가 무효
- 업로드한 인스턴스 수와 `BatchList::instanceCount()`가 다름
- 배치 목록이 비어 있음
- 인스턴스용 파이프라인이 캐시에 없음

폴백은 로그를 남기지 않고 조용히 일반 경로를 기록합니다.
`instanceUploadBytes=0`, `batches=0` 같은 통계나 로그로 원인을 추적할 수 있습니다.

### 5.1 다중 드로우 번들 경로 (5-A3)

`--multidraw on`이면 `FrameContext::multiDraw`가 켜지고 ScenePass는 instanced 경로보다 먼저
`recordMultiDraw()`를 기록합니다. 이 경로는 컬링된 `context.drawList`를 앞에서부터 훑어
**같은 mesh(pipeline)가 연속된 run**을 만듭니다. run 안의 각 오브젝트는 기존 per-object
경로와 같은 `ObjectPushConstants`(모델 행렬·texture/material/공간 인덱스)를 만들고,
`rhi::DrawCommand` / `rhi::DrawIndexedCommand` 배열에 push constant 뷰와 함께 담습니다.

`CommandEncoder::drawMulti()` / `drawMultiIndexed()`의 기본 구현은 명령마다 해당 push constant를
기록하고 개별 `draw()` / `drawIndexed()`를 기록합니다. 따라서 draw 순서와 상태 전이는 기존
per-object 경로와 같고, 깊이 on/off 모두 출력이 유지됩니다. ScenePass는 run 하나를 RHI draw
엔트리 하나로 세므로 `draws`가 줄고, 번들 안의 개별 draw는 `subDraws`로 따로 셉니다.
`vertices`와 `instances`는 제출한 정점/인덱스 수와 인스턴스 수를 그대로 누적합니다.
백엔드가 실제 다중 드로우 확장을 쓰려면 서브 draw별 push constant를 GPU 버퍼로 옮겨야 하므로,
현재 단계에서는 RHI 번들 경계와 인수 배열만 만들고 드라이버 제출 명령 수는 개별 draw와 같습니다.

`--multidraw off`면 기존 배치 인스턴싱 또는 per-object 경로를 그대로 씁니다.
`--instancing off --multidraw on`으로 같은 visible 집합의 두 경로를 비교할 수 있습니다.

---

## 6. 현재 한계

- **그림자 패스는 인스턴싱을 쓰지 않음**: `ShadowPass`는 아직 `World`를 직접 돌며 캐스터마다 draw를 하나씩 기록합니다. 그래서 10만 캐스터 장면에서는 ScenePass draw 수는 줄어도 shadow draw 수는 줄지 않습니다.
- **간접·GPU 컬링 경로와의 관계**: Phase 5에서 간접 드로우(5-B), GPU 컬링(5-C4), 다중 간접(5-C5) 경로가 추가됐습니다. 이 경로들은 인스턴스 경로보다 우선하며 모두 기본값 `off`인 opt-in이라, 켜져 있지 않으면 배치 인스턴싱이 기본 드로우 경로로 동작합니다. 아키텍처는 [../02-components/bindless-indirect.md](../02-components/bindless-indirect.md)에 정리되어 있습니다.
- **bindless on/off와 set 1 bind**: bindless on(기본)이면 set 1의 고정 크기 texture/material 배열을 파이프라인당 한 번 bind하므로 배치가 바뀌어도 재질 bind가 늘지 않습니다 (5-A). `--bindless off`이면 텍스처별 descriptor set을 배치가 바뀔 때마다 bind합니다.
- **투명 오브젝트 정렬 없음**: 배치로 묶는 과정은 visible 순서를 보존하지만, 배치별로 묶이면서 draw 순서는 visible 순서와 달라질 수 있습니다. 현재는 모두 불투명 깊이 테스트 경로라 결과가 같지만, 투명 렌더링을 추가하면 배치 순서와 정렬 규칙을 다시 정해야 합니다.
- **인스턴스 capacity 증가 시 재할당**: 슬롯 capacity가 부족하면 그 슬롯 버퍼를 해제·재할당합니다. 워밍업 중 최대 인스턴스 수에 도달하면 이후에는 할당이 늘지 않습니다.

---

## 7. 측정과 관련 문서

인스턴싱 도입 전후와 10만 오브젝트/인스턴스 비교는 [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md), 300프레임 수명·유지보수 검증은 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md)에 있습니다.
벤치마크 리포트의 `draws`, `batches`, `instancesPerDraw`, `instanceUploadBytes`, `instanceBuffers`, `instanceBufferBytes`, `instanceAllocations`, `segments batch` 필드가 이 흐름의 비용을 나타냅니다.

---

## 8. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/renderer/scene/batch_list.hpp`](../../../src/nxt/renderer/scene/batch_list.hpp), [`batch_list.cpp`](../../../src/nxt/renderer/scene/batch_list.cpp) | `BatchKey`, `InstanceData`, `Batch`, 두 번 훑기 배칭 |
| [`src/nxt/renderer/upload/instance_upload.hpp`](../../../src/nxt/renderer/upload/instance_upload.hpp), [`instance_upload.cpp`](../../../src/nxt/renderer/upload/instance_upload.cpp) | 16슬롯 ring, capacity 계획, 매핑 복사, `reserveAll` |
| [`src/nxt/renderer/passes/scene/scene_pass_record.cpp`](../../../src/nxt/renderer/passes/scene/scene_pass_record.cpp) | 인스턴스 경로 선택, binding 1, `firstInstance` draw |
| [`src/nxt/renderer/graph/renderer_graph.cpp`](../../../src/nxt/renderer/graph/renderer_graph.cpp) | 프레임별 upload/clear, 인스턴스 통계 수집 |
| [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) | `features.instancing`일 때 `buildBatches()` 호출과 `FrameContext` 연결 |
| [`shaders/scene/scene_instanced.vert`](../../../shaders/scene/scene_instanced.vert) | per-instance 행렬 네 열과 색 입력 |
