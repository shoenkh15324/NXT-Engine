# 컬링과 그리기 시퀀스

월드에 있는 객체들을 어떻게 컬링하고 GPU에 그리는지 설명합니다.

핵심 흐름은 둘로 나뉩니다.
① 컬링: 화면 밖 객체를 먼저 걸러 그릴 목록(DrawList)을 만들고, ② 기록: 그 목록을 순서대로 GPU 명령으로 바꿉니다.
용어가 먼저 나오면 [용어 사전](../00-glossary.md)에서 확인하세요.

---

## 1. 컬링과 그리기 명령

```mermaid
sequenceDiagram
    autonumber
    participant FrameLoop
    participant Record as recordFrame (Engine)
    participant Camera
    participant Renderer
    participant Graph as RenderGraph (프레임 로컬)
    participant Pool as TransientPool
    participant ScenePass
    participant EnvPass as EnvironmentPass
    participant CopyPass
    participant Encoder as CommandEncoder (Vulkan)
    participant Scheduler
    participant Worker as Worker (대표)
    participant Chunks as DrawListChunk[]
    participant World as World (SceneProxy 목록)
    participant Registries as Mesh/Texture 레지스트리
    participant Ctx as FrameContext

    FrameLoop->>Record: recordFrame(encoder, FrameTarget) (얇은 람다 경유)
    alt 카메라 계산이 켜짐
        Record->>Camera: setAspectFromSize(target.extent)
        Record->>Camera: view() / makeProjection(features)
        Record->>Camera: Frustum::fromViewProjection(projection × view)
        Camera-->>Record: view, projection, frustum
    else 카메라 계산이 꺼짐 (측정 모드)
        Record->>Record: 생성 시 캐시한 view/projection/frustum 사용
    end

    rect rgba(227,242,253,0.35)
    Note over Record,Chunks: 1) 병렬 컬링 — Renderer::cull() → buildDrawList()
    Record->>Renderer: cull(world, 카메라 frustum, cullingEnabled, drawList)
    Renderer->>Chunks: output.clear() + 앞쪽 chunkCount개 슬롯 clear (capacity 재사용)
    Renderer->>Scheduler: parallelFor(scheduler, 0, world.size, chunkFn)
    Scheduler->>Scheduler: chunkCount = min(원소 수, worker 수 × 4), base/extra로 연속 구간 분할
    par 청크마다 한 번씩 (완료 순서 무관)
        Scheduler->>Worker: chunkFn(chunk, begin, end) 제출
        Worker->>World: objects[begin, end) 읽기
        loop 자기 구간 [begin, end)
            alt 컬링이 꺼짐
                Worker->>Chunks: chunks[chunk].list.add(&object) (포인터만 복사)
            else World 공간
                Worker->>Worker: intersects(bounds, 카메라 frustum)
                opt 겹침
                    Worker->>Chunks: chunks[chunk].list.add(&object)
                end
            else Clip 공간
                Worker->>Worker: intersects(bounds, clipSpace frustum)
                opt 겹침
                    Worker->>Chunks: chunks[chunk].list.add(&object)
                end
            end
        end
    end
    Scheduler->>Scheduler: waitIdle() (parallelFor 내부, 모든 청크 완료까지 대기)
    Scheduler-->>Renderer: parallelFor 반환
    Renderer->>Chunks: chunk 0부터 순서대로 DrawList에 병합 (월드 순서 보존)
    Renderer-->>Record: cull 반환 (DrawList 포인터 목록만 소유, 객체 복사 없음)
    end

    Record->>Ctx: FrameTarget을 번역해 FrameContext 구성<br/>(색/깊이 view·image·format, extent, frameIndex,<br/>view/projection, 환경 토글, drawList span)
    Record->>Renderer: record(encoder, FrameContext, world)

    rect rgba(232,245,233,0.35)
    Note over Renderer,CopyPass: 2) 프레임 로컬 RenderGraph 선언 — 패스 순서는 sky → scene → grid → copy
    Renderer->>Renderer: offscreen 판정 (offscreen_ && colorImage 유효), sky/grid 토글 읽기
    Renderer->>Graph: importResource(color, depth) 가져오기<br/>offscreen면 swapchain color는 Present 유지 + sceneColor transient 생성
    opt sky가 켜짐
        Renderer->>EnvPass: declareSky(sceneTarget) — 색 Clear, 깊이 DontCare, 최종 ColorAttachmentOptimal
    end
    Renderer->>ScenePass: declare(sceneTarget, depth) — 색/깊이 쓰기 선언<br/>(sky 있으면 색 Load, 최종 layout과 storeDepth는 grid/offscreen에 따라 결정)
    opt grid가 켜짐
        Renderer->>EnvPass: declareGrid(sceneTarget, depth) — 깊이 DepthRead, 색 DepthWrite보다 뒤에 덮음
    end
    opt offscreen
        Renderer->>CopyPass: declare(sceneColor → swapchain color) — TransferSrc → TransferDst
    end
    Renderer->>Graph: compile()
    Graph->>Graph: 접근·생산자 검증 → 위상 정렬(제약 안에서는 선언 순서 유지)<br/>→ 수명 계산 → 패스별 배리어 계획 + 마무리(final) 배리어
    end

    alt 그래프 컴파일 성공
        rect rgba(255,243,224,0.4)
        Note over Graph,Encoder: 3) 그래프 실행 — 실행 시작에 transient를 한 번에 acquire하고 끝에 전부 반환한다
        Renderer->>Graph: execute(encoder, context, compiled, transientPool)
        Graph->>Pool: transient 수명 전체 acquire (형식·크기·밉·용도 키, 없으면 생성)
        loop 컴파일된 패스 순서대로
            Graph->>Encoder: 패스 앞 배리어 기록 (목적지가 ColorAttachment/DepthWrite면 렌더 패스 시작이 전담하므로 제외)
            alt sky 패스
                Graph->>EnvPass: recordSky(encoder, target, context)
                EnvPass->>Encoder: beginRenderPass (Clear / 깊이 DontCare)
                EnvPass->>Encoder: setViewport/setScissor, setPipeline(sky: 깊이 테스트·쓰기 끔)
                EnvPass->>Encoder: pushConstants(Fragment: 역행렬 행렬, 프리셋 색, 카메라 위치)
                EnvPass->>Encoder: draw(3) (버텍스 버퍼 없이 풀스크린 삼각형)
                EnvPass->>Encoder: endRenderPass()
            else scene 패스
                Graph->>ScenePass: record(encoder, target, context, ScenePassResources)
                ScenePass->>Encoder: beginRenderPass(target)
                opt 그릴 물체가 있음
                    ScenePass->>Encoder: setViewport / setScissor (extent)
                end
                ScenePass->>ScenePass: unit/indexed 파이프라인 조회, fallback 텍스처 조회<br/>viewProjection = projection × view를 한 번만 계산
                loop drawList 포인터를 순서대로
                    ScenePass->>Registries: meshes.find(mesh), textures.find(texture) (없으면 fallback set)
                    ScenePass->>ScenePass: MVP 계산 (World: VP×model, Clip: model 그대로)<br/>push 상수 구성 (mvp, 색, textured·metallic·roughness)
                    alt 업로드된 메시가 있음
                        opt indexed 파이프라인이 아직 안 묶임
                            ScenePass->>Encoder: setPipeline(indexed), boundEntry/boundSet 캐시 초기화
                        end
                        opt 메시가 바뀜
                            ScenePass->>Encoder: setVertexBuffer(mesh 버퍼)
                            opt 인덱스 메시
                                ScenePass->>Encoder: setIndexBuffer(U32)
                            end
                        end
                        opt descriptor set이 바뀜
                            ScenePass->>Encoder: bindDescriptorSet(set, 0)
                        end
                        ScenePass->>Encoder: pushConstants(Vertex, MVP·색·useTexture)
                        alt 인덱스 메시
                            ScenePass->>Encoder: drawIndexed(count, firstIndex, vertexOffset)
                        else 비인덱스 메시
                            ScenePass->>Encoder: draw(vertexCount, firstVertex)
                        end
                    else 메시 없음 (단위 삼각형)
                        opt unit 파이프라인이 아직 안 묶임
                            ScenePass->>Encoder: setPipeline(unit), setVertexBuffer(공유 단위 삼각형 버퍼)
                        end
                        opt descriptor set이 바뀜
                            ScenePass->>Encoder: bindDescriptorSet(set, 0)
                        end
                        ScenePass->>Encoder: pushConstants(Vertex, MVP·색·useTexture)
                        ScenePass->>Encoder: draw(3)
                    end
                end
                ScenePass->>Encoder: endRenderPass()
            else grid 패스
                Graph->>EnvPass: recordGrid(encoder, target, context)
                EnvPass->>Encoder: beginRenderPass (색 Load / 깊이 Load, 씬 결과 위에 덮음)
                EnvPass->>Encoder: setViewport/setScissor, setPipeline(grid: 깊이 LessOrEqual 테스트, 쓰기 끔, 블렌드)
                EnvPass->>Encoder: frameIndex % 16 슬롯에 uniform 복사 후 bindDescriptorSet(0)
                EnvPass->>Encoder: draw(3) (버텍스 버퍼 없이 풀스크린 삼각형)
                EnvPass->>Encoder: endRenderPass()
            else copy 패스 (offscreen)
                Graph->>CopyPass: record(encoder, sceneColor image, swapchain image, extent)
                CopyPass->>Encoder: copyImage (TransferSrcOptimal → TransferDstOptimal)
            end
        end
        Graph->>Encoder: 마무리 배리어 (offscreen swapchain을 TransferDst → Present로 복귀)
        Graph->>Pool: releaseAll (할당을 풀에 캐시, 파괴하지 않음)
        end
    else 그래프 컴파일 실패
        Renderer->>Renderer: 오류 로깅
        Renderer->>ScenePass: record(직접 그리기 fallback, Clear로 시작)
        ScenePass-->>Renderer: fallback 기록 완료
    end

    Renderer-->>Record: visible 수 반환 (sky/grid/copy의 draw는 세지 않음)
    Record-->>FrameLoop: draw call 수 반환
    Note over FrameLoop,Encoder: 이후 submit/present는 FrameLoop가 담당하고, 본 다이어그램의 기록은 GPU 실행이 아니다 (명령 기록만)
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
정점 버퍼 → 위치 속성 location 0 → scene.vert의 inPosition
정점 버퍼 → UV 속성 location 1 → scene.vert의 inTexCoord
정점 버퍼 → 노멀 속성 location 2 → scene.vert의 inNormal
프레임 공통 uniform → descriptor set 0 binding 0 → scene.vert·scene.frag의 frame
WorldObject.texture → descriptor set 1 binding 0 → scene.frag의 sampler2D
WorldObject.model     → pushConstants object.uTransform (World: 모델, Clip: 변환 그대로)
WorldObject.color     → pushConstants object.color
texture 유무          → pushConstants object.params.x → object.params.x
metallic·roughness    → pushConstants object.params.y·z (4-B3 셰이딩 입력)
공간 플래그           → pushConstants object.params.w (World/Clip)

scene.vert
  gl_Position   = object.params.w > 0.5 ? position : frame.uViewProjection * (object.uTransform * vec4(inPosition, 1.0))
  fragColor     = object.color.rgb
  fragTexCoord  = inTexCoord
  fragUseTexture = object.params.x   (flat)
  fragClipSpace = object.params.w > 0.5   (flat)
  fragNormal    = normalize(transpose(inverse(mat3(frame.uView * object.uTransform))) * inNormal)  (뷰 공간)
  fragViewPos   = (frame.uView * position).xyz

scene.frag
  baseColor = fragColor; texture가 있으면 texture(set 1, binding 0).rgb를 곱한다
  Clip 공간 회귀 경로(fragClipSpace > 0.5)는 baseColor 단색을 그대로 출력한다
  metallic = object.params.y, roughness = max(object.params.z, 0.04)
  V = normalize(-fragViewPos), N = normalize(fragNormal), L = normalize(frame.uLightDirection.xyz)
  Lambert diffuse + Schlick-GGX specular에 frame.uLightColor.rgb를 곱해 더하고
  baseColor * frame.uAmbient.rgb를 더한다 (4-B3)
  outColor = vec4(radiance, 1.0)
       ↓ 색상 출력
색상 이미지에 결과 기록
```

`WorldObject.color`는 재질 스냅샷의 `baseColorFactor`(linear RGB)입니다.
재질 핸들이 없으면 `SceneObject.color`가 그대로 쓰이고, metallic은 0, roughness는 1입니다.
상세 계약은 [material-contract.md](../../assets/material-contract.md)에 있습니다.

descriptor set은 텍스처 업로드가 끝난 직후 한 번만 기록합니다.
비동기 로딩 중에는 `WorldObject.texture`가 예약 핸들이라 `TextureRegistry::find()`가 `nullptr`이므로 1x1 흰색 fallback을 묶고 `useTexture = 0`으로 sampling을 생략합니다.
업로드가 끝나면 다음 프레임부터 실제 set을 묶습니다.
프레임 중에는 `bindDescriptorSet()`으로 이미 기록된 set만 묶으므로, in-flight 제출과 갱신이 경쟁하지 않습니다.

샌드박스의 `--objects` 모드(`buildBenchmarkWorld()`)는 카메라 행렬 없이 clip 공간에 직접 그립니다.
오브젝트 변환은 `translation({x, y, 0.5}) * scale(s)` 행렬이고, 정점 `(vx, vy, vz)`에 적용하면 `(s*vx+x, s*vy+y, s*vz+0.5)`가 됩니다.
그래서 이 모드는 3D 카메라가 아니라 화면 좌표에 바로 찍는 회귀 비교용입니다.

핵심 코드: [`src/nxt/renderer/draw_list.cpp`](../../../src/nxt/renderer/draw_list.cpp), [`src/nxt/renderer/renderer.cpp`](../../../src/nxt/renderer/renderer.cpp), [`shaders/scene.vert`](../../../shaders/scene.vert), [`shaders/scene.frag`](../../../shaders/scene.frag).

---

## 3. 이미지와 Render Pass 준비

```mermaid
sequenceDiagram
    autonumber
    participant FrameLoop
    participant RHI as RHI (Vulkan 백엔드)
    participant Encoder as 레인 CommandEncoder (Vulkan)
    participant Vk as Vulkan 드라이버

    rect rgba(227,242,253,0.35)
    Note over FrameLoop,RHI: 1) 깊이 타깃 준비 — FrameLoop 생성 시, 이후 리사이즈 recreate마다 재생성
    FrameLoop->>RHI: createImage (깊이 형식 D32SFloatS8Uint, extent, DepthStencilAttachment)
    RHI->>Vk: vkCreateImage + 메모리 요구량 조회 + 할당 + 바인드
    RHI-->>FrameLoop: ImageAllocation (image + memory)
    FrameLoop->>RHI: createImageView(image, format)
    RHI->>Vk: vkCreateImageView (깊이 aspect, base mip 0, 1개 밉, 1개 레이어)
    RHI-->>FrameLoop: depthView
    Note over FrameLoop: 깊이 이미지와 뷰는 FrameLoop가 소유한다<br/>(색상 이미지는 swapchain이 소유하고 뷰만 빌려 쓴다)
    end

    rect rgba(232,245,233,0.35)
    Note over Encoder,Vk: 2) 매 패스 beginRenderPass — 렌더 패스는 형식·layout·loadOp 조합으로 캐시한다
    Encoder->>Encoder: passActive 아님 확인, 이전에 묶은 파이프라인 초기화
    Encoder->>Encoder: RenderPassKey 조회<br/>(색/깊이 형식, 색/깊이 최종 layout, 색/깊이 loadOp, storeDepth)
    alt 키가 없음 (첫 사용 또는 조합이 바뀜)
        Encoder->>Vk: vkCreateRenderPass<br/>색: Store, 초기 layout은 Load일 때만 ColorAttachmentOptimal<br/>깊이: storeDepth일 때만 Store, 초기 layout은 Load일 때만 DepthStencilAttachmentOptimal<br/>부착물 참조 2개 + 외부↔subpass 의존성 2개
        Vk-->>Encoder: vk::RenderPass (encoder 캐시에 보관)
    else 키가 이미 있음
        Encoder->>Encoder: 캐시된 RenderPass 재사용
    end
    Encoder->>Encoder: FramebufferKey 조회 (RenderPass 핸들 + 색/깊이 view 핸들 + extent)
    alt 키가 없음
        Encoder->>Vk: vkCreateFramebuffer ([색 view, 깊이 view], extent)
        Vk-->>Encoder: vk::Framebuffer (encoder 캐시에 보관)
    else 키가 이미 있음
        Encoder->>Encoder: 캐시된 Framebuffer 재사용 (같은 view 조합이 다시 오면 그대로 쓴다)
    end
    Encoder->>Encoder: clearValues 구성 [clearColor, clearDepth=1.0·stencil=0]<br/>(실제 clear는 loadOp가 Clear일 때 GPU 실행 시점에 일어난다)
    Encoder->>Vk: vkCmdBeginRenderPass (renderPass, framebuffer, renderArea, clearValues, Inline)
    Vk-->>Encoder: 명령 기록만 됨 (GPU 실행은 submit 이후)
    Note over Encoder: 패스 안에서는 setPipeline/draw 등이 이 encoder를 통해 기록된다<br/>(파이프라인 자체는 Renderer 생성 시 색/깊이 형식으로 만든 호환용 RenderPass로 미리 만들어 둔다)
    Encoder->>Vk: vkCmdEndRenderPass()
    Encoder->>Encoder: passActive 해제 — 캐시는 비우지 않는다 (한 커맨드 버퍼에 패스가 여러 개일 수 있음)
    end

    rect rgba(255,243,224,0.4)
    Note over FrameLoop,Encoder: 3) 정리 — 캐시는 encoder 수명 끝에서만 파괴한다
    alt 리사이즈 (FrameLoop::recreate)
        FrameLoop->>Encoder: 레인 파괴 전에 fence 대기 + device idle (encoder 캐시 포함)
        FrameLoop->>RHI: destroyImageView(depthView) 먼저
        FrameLoop->>RHI: destroyImage(깊이 ImageAllocation)
        FrameLoop->>RHI: swapchain 재생성 후 새 extent로 깊이 타깃 재생성
    else 프레임 루프 종료
        FrameLoop->>Encoder: 모든 레인 fence 대기 + device idle 후 encoder 파괴<br/>→ 캐시한 Framebuffer와 RenderPass를 여기서만 파괴
    end
    end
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
