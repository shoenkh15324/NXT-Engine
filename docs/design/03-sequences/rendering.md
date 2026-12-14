# 컬링과 그리기 시퀀스

월드에 있는 객체들을 어떻게 컬링하고 GPU에 그리는지 설명합니다.

핵심 흐름은 둘로 나뉩니다.
① 컬링: 화면 밖 객체를 먼저 걸러 그릴 목록(DrawList)을 만들고, ② 기록: 그 목록을 순서대로 GPU 명령으로 바꿉니다.
용어가 먼저 나오면 [용어 사전](../00-glossary.md)에서 확인하세요.

---

## 1. 컬링과 그리기 명령

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop
    participant Record as record 람다
    participant World
    participant Renderer
    participant Jobs as Scheduler/Worker
    participant Pass as ScenePass
    participant Encoder as CommandEncoder
    FrameRunner->>Record: record_(encoder, FrameTarget)
    Record->>Renderer: cull(world, frustum, culling, drawList)  ← 병렬 컬링 진입점
    Renderer->>Jobs: parallelFor(scheduler, 0, world.size(), chunkFn)
    Note over Jobs: worker 수 × 4 청크 상한으로 분할
    par 각 worker (청크마다)
        Jobs->>Worker: 잡 제출 (begin, end 범위)
        Worker->>World: 해당 범위 AABB-프러스텀 교차 검사
        Worker->>Worker: 보이는 포인터를 DrawListChunk에 push_back
    end
    Jobs->>Renderer: waitIdle()  ← 모든 청크 완료 대기
    Renderer->>Renderer: 청크 순서대로 DrawList에 병합 (월드 순서 보존)
    Record->>Renderer: record(encoder, FrameContext, world)
    Renderer->>Pass: record(encoder, RenderPassDesc, FrameContext)
    Pass->>Encoder: beginRenderPass(target)
    opt 그릴 물체가 있음
        Pass->>Encoder: setPipeline / setViewport / setScissor
        Pass->>Encoder: setVertexBuffer(공유 삼각형 버퍼 또는 메시 버퍼)
        loop 물체마다
            Pass->>Encoder: bindDescriptorSet(오브젝트 텍스처 set, 0)
            Pass->>Encoder: pushConstants(변환 행렬, 색상, useTexture)
            Pass->>Encoder: draw(...)
        end
    end
    Pass->>Encoder: endRenderPass()
    Pass-->>Renderer: 명령 기록 완료
    Renderer-->>Record: drawList의 물체 수
    Record-->>FrameRunner: draw call 수
```

---

## 2. 병렬 컬링 (1-B8)

- `Renderer::cull()`이 `Scheduler`를 통해 `parallelFor`로 청크를 worker에 제출합니다.
- 각 worker는 자기 청크만 훑고 `DrawListChunk`(64바이트 정렬, 캐시 라인 분리)에 씁니다.
- `waitIdle()`로 모든 청크 완료를 기다린 뒤, 청크 순서(=월드 순서)로 `DrawList`에 병합합니다.
- 컬링이 꺼져 있으면(`cullingEnabled=false`) 교차 검사 없이 모든 오브젝트를 담습니다.
- 결과는 순차 `buildDrawList()`와 draw 순서·개수까지 같습니다.

명령 기록과 GPU 실행은 서로 다른 시점입니다.
다음 데이터 흐름은 submit 후 GPU가 실행합니다.

```text
정점 버퍼 → 위치 속성 location 0 → triangle.vert의 inPosition
정점 버퍼 → UV 속성 location 1 → triangle.vert의 inTexCoord
WorldObject.texture → descriptor set 0 binding 0 → triangle.frag의 sampler2D
WorldObject.model     → pushConstants uMVP (World: 투영×뷰×모델, Clip: 변환 그대로)
WorldObject.color     → pushConstants → object.color
texture 유무          → pushConstants params.x → object.params.x

triangle.vert
  gl_Position   = object.uMVP * vec4(inPosition, 1.0)
  fragColor     = object.color.rgb
  fragTexCoord  = inTexCoord
  fragUseTexture = object.params.x   (flat)

triangle.frag
  base = vec4(fragColor, 1.0)
  if (fragUseTexture > 0.5)
      base *= texture(baseColorTexture, fragTexCoord)
  outColor = base
       ↓ 색상 출력
색상 이미지에 결과 기록
```

descriptor set은 텍스처 업로드가 끝난 직후 한 번만 기록합니다.
비동기 로딩 중에는 `WorldObject.texture`가 예약 핸들이라 `TextureRegistry::find()`가 `nullptr`이므로 1x1 흰색 fallback을 묶고 `useTexture = 0`으로 sampling을 생략합니다.
업로드가 끝나면 다음 프레임부터 실제 set을 묶습니다.
프레임 중에는 `bindDescriptorSet()`으로 이미 기록된 set만 묶으므로, in-flight 제출과 갱신이 경쟁하지 않습니다.

샌드박스의 `--objects` 모드(`buildBenchmarkWorld()`)는 카메라 행렬 없이 clip 공간에 직접 그립니다.
오브젝트 변환은 `translation({x, y, 0.5}) * scale(s)` 행렬이고, 정점 `(vx, vy, vz)`에 적용하면 `(s*vx+x, s*vy+y, s*vz+0.5)`가 됩니다.
그래서 이 모드는 3D 카메라가 아니라 화면 좌표에 바로 찍는 회귀 비교용입니다.

핵심 코드: [`src/nxt/renderer/draw_list.cpp`](../../../src/nxt/renderer/draw_list.cpp), [`src/nxt/renderer/renderer.cpp`](../../../src/nxt/renderer/renderer.cpp), [`shaders/triangle.vert`](../../../shaders/triangle.vert), [`shaders/triangle.frag`](../../../shaders/triangle.frag).

---

## 3. 이미지와 Render Pass 준비

```mermaid
sequenceDiagram
    participant FrameRunner as FrameLoop 초기화
    participant RHI
    participant Encoder as beginRenderPass
    participant Vulkan
    FrameRunner->>RHI: createImage(깊이 형식, extent, 용도)
    RHI->>Vulkan: createImage()
    RHI->>Vulkan: getImageMemoryRequirements()
    RHI->>Vulkan: allocateMemory() / bindImageMemory()
    RHI-->>FrameRunner: ImageAllocation(image, memory)
    FrameRunner->>RHI: createImageView(image, format)
    RHI->>Vulkan: createImageView(aspect, mip, layer 범위)
    RHI-->>FrameRunner: depthView
    Note over Encoder: 매 프레임의 Render Pass 시작 시
    Encoder->>Encoder: 지난 Framebuffer 해제
    opt Render Pass가 없거나 색상·깊이 형식이 달라짐
        Encoder->>Encoder: 기존 Render Pass가 있으면 해제
        Encoder->>Vulkan: createRenderPass(colorFormat, depthFormat)
    end
    Encoder->>Vulkan: createFramebuffer(colorView, depthView, extent)
    Encoder->>Encoder: 배경색과 초기 깊이 clearValues 구성
    Encoder->>Vulkan: commandBuffer.beginRenderPass(beginInfo)
```

Swapchain의 색상 이미지는 Swapchain 경로에서 확보하고, 깊이 이미지는 `createDepthTarget()`이 별도로 만듭니다.
Render Pass 시작의 Vulkan 호출은 GPU 명령을 기록합니다.
Clear도 GPU 실행 시 수행됩니다.
이 경로는 같은 슬롯의 이전 제출 완료와 command buffer 초기화 이후에 진입합니다.

이름 주의: 여기서 **Render Pass**는 Vulkan 객체 이름(부착물 형식·clear·layout 규칙)이고, 앞 절의 **패스(ScenePass)** 는 그 안에서 그림을 그리는 엔진 단계입니다.
비슷한 이름이지만 가리키는 것이 다릅니다.

| 객체 | 역할 |
|---|---|
| Memory | 이미지 데이터를 저장할 메모리 |
| Image | 메모리에 연결된 이미지 자원 |
| ImageView | 이미지의 형식과 aspect·밉·레이어 접근 범위를 지정 |
| RenderPass | 부착물 형식, Clear·Store, 레이아웃, Subpass 사용 규칙 |
| Framebuffer | 실제 색상·깊이 ImageView와 크기를 연결 |

색상은 Clear 후 결과를 Store하고, 최종 레이아웃을 PresentSrc로 바꾼다.
깊이는 Clear 후 패스 안에서 사용하고, 패스 종료 후 내용 보존은 요구하지 않는다.
`endRenderPass()`에서 Framebuffer를 즉시 파괴하지 않고, 다음 안전한 재사용 시점까지 유지한다.
파이프라인 생성에 쓰는 호환용 Render Pass와 명령 기록용 Render Pass는 별개 객체이며 구성이 호환돼야 한다.

핵심 코드: [`src/nxt/graphics/backends/vulkan/resource/vulkan_image.cpp`](../../../src/nxt/graphics/backends/vulkan/resource/vulkan_image.cpp), [`src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp`](../../../src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp).
