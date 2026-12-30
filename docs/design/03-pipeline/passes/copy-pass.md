# 멀티패스와 CopyPass 상세

이 문서는 `multipass` 경로에서 transient offscreen 이미지에 씬을 그린 뒤 `CopyPass`로 swapchain 이미지에 복사하는 과정을 설명합니다.
직접 그리기 경로와의 차이, 채널 스왑 이유, 그래프 배리어까지 함께 다룹니다.

그래프 연결은 [../render-graph.md](../render-graph.md), 씬 부착물 설정은 [scene-pass.md](scene-pass.md)를 보세요.

---

## 1. multipass 경로가 켜지는 조건

`multipass`는 다음 두 조건이 모두 맞을 때만 실제 offscreen 경로가 됩니다.

1. 샌드박스 기능 플래그 `features.multipass`가 켜져 있음
2. swapchain이 `TransferDst` 사용을 지원함 (`swapchain_->supportsTransferDst()`)

표면이 transfer 대상 이미지를 지원하지 않으면 Engine 생성자에서 경고를 남기고 직접 그리기 경로를 유지합니다.

```text
multipass requested but swapchain transfer dst unsupported; direct path kept
```

그리고 `RendererDesc::offscreenEnabled = features.multipass && multipassSupported`로 Renderer에 전달됩니다.
`Renderer`는 생성 시 이 값으로 `offscreen_`을 정하고, `record()`에서는 `offscreen_ && context.colorImage.valid()`까지 확인해 `useOffscreen`을 정합니다.
`colorImage`는 swapchain 이미지 핸들이므로 복사 대상이 없는 호출에서는 자동으로 직접 경로로 남습니다.

샌드박스 기본값은 `multipass = true`입니다.

---

## 2. 직접 그리기 경로와 offscreen 경로 비교

### 2.1 직접 그리기

`multipass`가 꺼져 있으면 sky·scene·grid가 swapchain 색 이미지에 바로 그립니다.

- `color`를 `importResource("color", context.color, context.colorFormat)`으로 가져옵니다. 시작 usage는 기본 `ColorAttachment`, 종료 usage는 없습니다.
- transient 자원과 `copy` 패스를 만들지 않습니다.
- ScenePass의 색 최종 layout은 `grid`가 켜져 있으면 `ColorAttachmentOptimal`(뒤의 grid가 이어 그림), 아니면 `PresentSrc`입니다.
- grid의 색 최종 layout은 `PresentSrc`입니다.
- 마지막 패스가 색을 `PresentSrc`로 끝내므로 별도 마무리 배리어 없이 present할 수 있습니다.

### 2.2 offscreen 경로

`multipass`가 켜져 있으면 중간 색 이미지를 transient로 만듭니다.

- swapchain 색 `color`는 `importResource("color", ..., Present, Present)`로 가져옵니다. 프레임 시작과 종료가 모두 `Present`입니다.
- transient `sceneColor`를 `Graph::createResource`로 만듭니다. 형식은 `offscreenColorFormatFor(context.colorFormat)`, 크기는 `context.extent`, 밉 수는 1입니다.
- `sceneTarget`은 `sceneColor`가 되고 sky·scene·grid가 그 이미지에 그립니다.
- `copy` 패스가 `sceneColor`를 읽어 swapchain `color`에 `TransferDst`로 씁니다.
- 그래프 마무리 배리어가 swapchain `color`를 `TransferDst`에서 `Present`로 되돌립니다.
- transient `sceneColor`는 실행이 끝나면 `TransientPool`에 반환됩니다.

```mermaid
flowchart LR
    A["sky → scene → grid"] --> B["transient sceneColor (RGBA)"]
    B --> C["CopyPass copyImage"]
    C --> D["swapchain color (BGRA)"]
    D --> E["finalBarrier → Present"]
```

---

## 3. offscreen 색 형식과 R/B 채널 스왑

### 3.1 dzn의 BGRA 부착물 회피

WSLg의 Vulkan-on-D3D12 드라이버(dzn)는 `B8G8R8A8_SRGB` 일반 이미지를 render pass 색 부착물로 쓰면 장치를 잃는 문제가 있었습니다.
자세한 증상은 [issues/0002](../../../issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md)에 있습니다.

그래서 offscreen 색 형식은 swapchain이 BGRA 계열이면 같은 sRGB/UNORM 성질의 RGBA 계열로 바꿉니다.

```cpp
constexpr rhi::Format offscreenColorFormatFor(rhi::Format swapchainFormat) noexcept {
    switch (swapchainFormat) {
        case rhi::Format::B8G8R8A8Srgb:
            return rhi::Format::R8G8B8A8Srgb;
        case rhi::Format::B8G8R8A8Unorm:
            return rhi::Format::R8G8B8A8Unorm;
        default:
            return swapchainFormat;
    }
}
```

swapchain이 이미 RGBA 형식이면 offscreen도 같은 형식을 씁니다.

### 3.2 채널 순서를 맞추는 곳

CopyPass는 필터나 색 변환 없이 `copyImage`로 바이트를 그대로 복사합니다.
offscreen이 RGBA, swapchain이 BGRA면 복사 결과의 R과 B가 뒤바뀝니다.
이를 보정하기 위해 렌더러는 대상 형식과 swapchain 형식이 다르면 다음 세 곳에서 R/B를 맞바꿉니다.

1. **Clear 색**: `swappedClearColor(kClearColor)`로 red와 blue를 바꿔 clear합니다.
2. **씬 프래그먼트**: `FrameUniforms::ambient.w`에 스왑 플래그를 넣고, `scene.frag`의 `encodeOutputColor()`가 출력 rgb를 `bgr`로 바꿉니다.
3. **sky·grid 셰이더**: sky는 `cameraPos.w`, grid는 `minor.w`에 스왑 플래그를 넣어 출력 rgb를 필요할 때 `bgr`로 바꿉니다.

파이프라인도 `target.colorFormat` 기준으로 캐시에서 고릅니다.
그래서 렌더러는 swapchain 형식용 파이프라인과 offscreen 회피 형식용 파이프라인을 생성 시 모두 만들어 둡니다.

```cpp
const rhi::Format sceneTargetFormat = useOffscreen ? offscreenColorFormat_ : context.colorFormat;
const bool swapColorChannels = sceneTargetFormat != context.colorFormat;
```

---

## 4. 그래프 선언과 배리어

### 4.1 CopyPass 선언

`CopyPass::declare()`는 `copy` 패스를 추가합니다.

```text
읽기: sceneColor — TransferSrc
쓰기: color — TransferDst
```

`CopyPass`는 상태가 없습니다.
파이프라인·descriptor·버퍼를 소유하지 않고 `record()`에서 `copyImage` 명령 하나만 기록합니다.

### 4.2 경계별 자원 전이

offscreen 경로에서 색 자원은 다음처럼 진행됩니다.

| 시점 | 대상 | 전이 | 기록 주체 |
|---|---|---|---|
| scene 첫 사용 | `sceneColor` | 없음 → `ColorAttachment` | RenderPass 시작이 Undefined에서 부착물로 전이 (그래프 배리어 단계는 계획되지만 기록 생략) |
| copy 앞 | `sceneColor` | `ColorAttachment` → `TransferSrc` | 그래프가 `TransferSrcOptimal` 배리어 기록 |
| copy 앞 | `color` | `Present` → `TransferDst` | 그래프가 `TransferDstOptimal` 배리어 기록. 시작이 Present라 oldLayout은 Undefined로 기록 |
| copy 뒤 마무리 | `color` | `TransferDst` → `Present` | 그래프가 `PresentSrc` 마무리 배리어 기록 |

배리어 계획은 `ResourceUsage`를 layout·stage·access로 옮겨 기록합니다.
`CopyPass`는 이미 `TransferSrcOptimal`/`TransferDstOptimal`에 있다고 가정하고 `copyImage`만 기록합니다.
layout 전이는 그래프 실행의 책임입니다.

### 4.3 scene/grid의 최종 layout

offscreen 경로에서는 뒤에 copy가 있으므로 scene/grid가 색을 `PresentSrc`로 끝내지 않습니다.

- ScenePass `colorFinalLayout`: `gridOn || useOffscreen`이면 `ColorAttachmentOptimal`
- GridPass `colorFinalLayout`: `useOffscreen`이면 `ColorAttachmentOptimal`, 아니면 `PresentSrc`
- copy가 읽기 직전에 그래프가 `ColorAttachmentOptimal → TransferSrcOptimal`로 전이

---

## 5. CopyPass::record

`Renderer::buildGraph()`는 copy 콜백에서 다음을 호출합니다.

```cpp
copyPass_.record(encoder, resources.image(sceneTarget), frameContext.colorImage, frameContext.extent);
```

`CopyPass::record()`는 원본·대상 이미지가 유효하고 크기가 0이 아닌지 확인한 뒤 한 번의 이미지 복사를 기록합니다.

```cpp
encoder.copyImage(rhi::ImageCopy{
    .source = source,
    .sourceLayout = rhi::ImageLayout::TransferSrcOptimal,
    .destination = destination,
    .destinationLayout = rhi::ImageLayout::TransferDstOptimal,
    .extent = extent,
});
```

크기가 같은 이미지 사이 복사라 필터가 필요 없으므로 blit이 아니라 `copyImage`를 씁니다.
스케일링이 생기면 `blitImage`로 바꾸면 됩니다.

Swapchain 이미지의 view가 아니라 `context.colorImage`를 복사 대상으로 넘기는 이유는 RHI의 view 핸들에서 이미지 핸들을 되찾을 수 없기 때문입니다.
그래서 `FrameTarget`과 `FrameContext`가 view와 실제 이미지 핸들을 함께 전달합니다.

---

## 6. TransientPool과 300프레임 수명

offscreen `sceneColor`는 프레임이 끝나면 파괴되지 않고 `TransientPool`에 반환됩니다.
풀 키는 형식·크기·밉 수·사용 용도 플래그입니다.
`sceneColor`의 용도 플래그는 ColorAttachment와 TransferSrc의 합집합입니다.

다음 프레임 같은 해상도·형식이면 풀에서 같은 이미지를 다시 꺼내므로 매 프레임 이미지를 할당하지 않습니다.
창 크기가 바뀌면 새 크기 키로 한 번 더 할당하고, 이전 크기 항목은 풀에 남아 있다가 Renderer 종료 시 `destroyAll()`로 모두 해제됩니다.
현재는 수명 기반 메모리 aliasing을 하지 않으므로 동시에 꺼낸 다른 transient 자원과 같은 이미지를 공유하지 않습니다.

`transientBytes` 통계는 풀에 캐시된 항목들의 추정 크기 합입니다.
기본 데모 1280×720 RGBA8의 `sceneColor` 한 장이면 대략 3.6MiB 수준으로 잡힙니다.

---

## 7. 한계와 비용

- offscreen 경로는 화면 크기 이미지를 하나 더 쓰고 마지막에 전체 이미지를 복사하므로 대역폭 비용이 추가됩니다.
- 서로 다른 해상도로의 업스케일·다운스케일이나 필터링은 지원하지 않습니다.
- dzn 채널 스왑은 LDR offscreen 형식과 swapchain 형식이 다를 때를 가정한 raw copy 보정입니다. HDR 후처리(5-D4)는 `PostProcessPass`가 tonemap 결과를 swapchain 색 부착물에 직접 쓰고 채널 스왑을 적용하지 않으므로, `CopyPass`는 후처리 off의 LDR 경로에서만 이 보정을 사용합니다.
- `CopyPass`는 후처리 off 경로에서 "그래프만으로 패스를 자원으로 연결해 실행하는 경로"를 증명하는 최소 복사 패스입니다. HDR bloom·tonemap은 `PostProcessPass`가 담당합니다 (5-D4).

---

## 8. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/renderer/passes/copy_pass.hpp`](../../../../src/nxt/renderer/passes/copy_pass.hpp), [`copy_pass.cpp`](../../../../src/nxt/renderer/passes/copy_pass.cpp) | 그래프 선언과 `copyImage` 기록 |
| [`src/nxt/renderer/renderer_desc.hpp`](../../../../src/nxt/renderer/renderer_desc.hpp) | `offscreenColorFormatFor()`, `RendererDesc::offscreenEnabled` |
| [`src/nxt/renderer/renderer.cpp`](../../../../src/nxt/renderer/renderer.cpp) | offscreen 설정 보관·자원 생성 |
| [`src/nxt/renderer/graph/renderer_graph.cpp`](../../../../src/nxt/renderer/graph/renderer_graph.cpp) | offscreen 자원 import, copy 선언, 채널 스왑 플래그 |
| [`src/nxt/renderer/graph/transient_pool.cpp`](../../../../src/nxt/renderer/graph/transient_pool.cpp) | transient 이미지 풀과 배리어 기록 |
| [`shaders/scene/scene.frag`](../../../../shaders/scene/scene.frag), [`shaders/environment/sky.frag`](../../../../shaders/environment/sky.frag), [`shaders/environment/grid.frag`](../../../../shaders/environment/grid.frag) | offscreen R/B 스왑 출력 |
