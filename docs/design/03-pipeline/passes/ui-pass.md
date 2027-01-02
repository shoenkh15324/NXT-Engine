# UiPass — UI 그리기 패스

`UiPass`는 7-A0에서 추가된 패스로, `nxt::ui::UiDrawData`를 받아 화면 위에 UI를 그립니다.
UI 라이브러리(ImGui)를 전혀 모르고, **정점·인덱스·draw 명령 목록만 소비**합니다.

---

## 1. 언제 실행되는가

UI는 3D 씬과 후처리가 끝난 **뒤**, present **앞**에 그려집니다.

```text
scene → volumetric → postprocess(tonemap) 또는 copy → ui → present
```

- `RenderFeatures::ui`가 `on`이고, `FrameContext::uiDrawData`가 비어 있지 않을 때만 그래프에 `ui` 패스가 추가됩니다.
- UI가 꺼져 있으면 그래프 순서와 3D 렌더링은 기존과 같습니다.
- offscreen `multipass` 경로에서는 UI를 offscreen 색에 그린 뒤 `CopyPass`가 swapchain으로 복사합니다.
- 후처리 경로에서는 `tonemap`이 swapchain 색에 LDR 결과를 쓴 뒤 UI 패스가 `Load`로 이어받습니다.

---

## 2. 파이프라인과 자원

`UiPass`는 생성할 때 다음과 같은 GPU 자원을 한 번만 만듭니다.

| 자원 | 용도 |
|---|---|
| `descriptorLayout_`, `descriptorPool_`, `sampler_` | 폰트 아틀라스용 combined image sampler descriptor |
| `pipeline_` | UI용 알파 블렌딩 그래픽스 파이프라인 |
| `fontAtlas_` | ImGui가 만든 폰트 아틀라스 텍스처 |
| `slots_` | 프레임 슬롯별 동적 vertex/index 버퍼 |

- 파이프라인은 **생성 시에만** 만듭니다. 프레임 중에는 다시 만들지 않습니다.
- 정점·인덱스 버퍼는 `HostVisible | HostCoherent`로 만들고, 프레임 슬롯마다 재사용합니다.
- 폰트 아틀라스는 `TextureUploader`(기존 텍스처 업로드 경로)로 올립니다.

---

## 3. 정점 배치

`UiVertex`는 20바이트입니다.

| location | 데이터 | 형식 |
|---|---|---|
| 0 | 화면 좌표 (x, y) | `R32G32_SFLOAT` |
| 1 | 텍스처 좌표 (u, v) | `R32G32_SFLOAT` |
| 2 | 색상 (RGBA) | `R8G8B8A8_UNORM` |

색상은 ImGui의 `ImU32` 패킹 값을 그대로 사용합니다.

---

## 4. 좌표 변환과 scissor

UI는 좌상단이 `(0,0)`인 픽셀 좌표를 사용합니다.
`ui.vert`는 이를 NDC로 바꿉니다.

```glsl
// Vulkan NDC는 y가 아래 방향이다. UI 좌표를 그대로 옮기려면 y를 뒤집지 않는다.
vec2 ndc = vec2(
    (x / extent.x) * 2.0 - 1.0,
    (y / extent.y) * 2.0 - 1.0
);
```

각 draw 명령의 `UiClipRect`는 `CommandEncoder::setScissorRect()`로 GPU scissor에 반영됩니다.
scissor는 프레임버퍼 좌상단 기준 픽셀 좌표입니다. RHI에는 7-A0에서 `ScissorRect` 타입과 `setScissorRect()`가 추가되었습니다.

---

## 5. draw 기록 순서

```cpp
encoder.beginRenderPass(target);
encoder.setViewport(target.extent);
encoder.setScissor(target.extent);
encoder.setPipeline(pipeline_);
encoder.bindDescriptorSet(fontAtlas_->descriptorSet, 0);
encoder.pushConstants(ShaderStage::Vertex, extent);
encoder.setVertexBuffer(0, slot.vertices.buffer);
encoder.setIndexBuffer(slot.indices.buffer, 0, IndexType::U32);

for (const UiDrawCommand& command : drawData.commands) {
    encoder.setScissorRect(clip);
    encoder.drawIndexed(command.indexCount, 1, command.indexOffset, command.vertexOffset, 0);
}
encoder.endRenderPass();
```

- draw 명령마다 scissor만 바꾸고 파이프라인·descriptor는 유지합니다.
- `vertexOffset`은 `drawIndexed`의 base vertex로 전달되므로 ImGui의 draw list offset을 그대로 쓸 수 있습니다.

---

## 6. 활성화 조건과 제한

- `--ui on`일 때만 `UiDrawData`가 만들고 그려집니다.
- 폰트 아틀라스 업로드가 실패하면 경고 로그를 남기고 UI 패스를 비활성화합니다.
- 7-A0는 폰트 아틀라스 하나만 지원합니다. 아이콘·미리보기 텍스처는 이후 단계에서 확장합니다.
- 실제 Editor 셸·패널 레이아웃·입력 포커스 라우팅은 7-A1·7-A2의 범위입니다.

---

## 7. 관련 문서·소스

- [UI 컴포넌트 설계](../../02-components/ui.md)
- [UI 라이브러리 결정](../../decisions/0001-ui-library.md)
- `src/nxt/renderer/passes/ui/ui_pass.hpp`, `ui_pass.cpp`
- `shaders/ui/ui.vert`, `shaders/ui/ui.frag`
- `src/nxt/renderer/graph/renderer_graph.cpp`의 `declareUiPass`
