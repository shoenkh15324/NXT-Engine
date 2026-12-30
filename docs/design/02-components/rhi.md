# RHI (Rendering Hardware Interface) 설계

RHI는 Vulkan 같은 하위 그래픽스 API를 추상화한 인터페이스입니다.

이 문서는 RHI가 어떤 역할을 하는지, Vulkan 백엔드와 어떻게 연결되는지 설명합니다.

---

## 1. RHI의 목적

NXT Engine은 현재 Vulkan만 지원하지만, 향후 DirectX, Metal 등을 추가할 가능성을 고려해 **추상화 계층**을 두었습니다.

게임 코드(Engine, Renderer)는 Vulkan을 직접 호출하지 않고, RHI 인터페이스를 통해 GPU와 통신합니다.

```
게임 코드 → RHI → Vulkan → GPU 드라이버 → GPU
```

---

## 2. 주요 추상화

| RHI 개념 | 역할 | Vulkan 대응 |
|---|---|---|
| Instance | Vulkan 사용의 시작점 | `vkCreateInstance` |
| Surface | 운영체제 창과 Vulkan 연결 | `VkSurfaceKHR` |
| Device | 사용할 GPU의 논리 장치 | `VkDevice` |
| Swapchain | 화면에 보여줄 이미지 관리 | `VkSwapchainKHR` |
| BufferAllocation | 버퍼 + 메모리 할당 쌍 | `VkBuffer` + `VkDeviceMemory` |
| ImageAllocation | 이미지 + 메모리 할당 쌍 | `VkImage` + `VkDeviceMemory` |
| Fence | GPU 작업 완료 신호 | `VkFence` |
| Semaphore | GPU 큐 작업 순서 조정 | `VkSemaphore` |
| CommandBuffer | GPU 명령 기록 | `VkCommandBuffer` |
| Pipeline | 그래픽스 파이프라인 상태 | `VkPipeline` |
| Sampler | 텍스처를 읽는 필터·주소 규칙 | `VkSampler` |
| DescriptorSetLayout | set에 무엇이 몇 번으로 들어가는지 정한 규칙 | `VkDescriptorSetLayout` |
| DescriptorPool | descriptor set 발급·회수 | `VkDescriptorPool` |
| DescriptorSet | 규칙대로 실제 자원이 꽂힌 묶음 | `VkDescriptorSet` |

---

## 3. Sampler와 descriptor (2-B3)

2-B3은 base color 텍스처 하나를 셰이더에 연결하기 위한 최소 경로만 추가했습니다.

쉽게 말하면 descriptor는 셰이더가 "이 텍스처를 써라"라고 찾을 수 있게 미리 적어 두는 주소록입니다.
layout은 주소록의 양식(몇 번에 무엇을 넣을지)이고, set은 양식에 맞게 실제로 채운 한 벌입니다.

| RHI API | 역할 |
|---|---|
| `createSampler()` / `destroySampler()` | 필터·밉·주소 모드를 가진 sampler 생성·해제 |
| `createDescriptorSetLayout()` | set 번호별 binding 모양 정의 |
| `createDescriptorPool()` / `destroyDescriptorPool()` | set 발급·회수 |
| `allocateDescriptorSet()` / `freeDescriptorSet()` | 텍스처 하나당 set 하나 |
| `updateCombinedImageSampler()` | image view + sampler를 binding에 기록 |
| `CommandEncoder::bindDescriptorSet()` | 기록 중인 pipeline에 set 바인딩 |
| `GraphicsPipelineDesc::descriptorSetLayouts` | pipeline layout에 들어갈 set layout 순서 |

수명 규칙은 다음과 같습니다.

- descriptor set layout과 pool은 set보다 오래 살아야 합니다.
- set은 텍스처 업로드 직후 한 번만 기록하고 프레임 중 다시 쓰지 않습니다.
- pipeline layout이 set layout을 참조하므로 pipeline을 set layout보다 먼저 해제합니다.
- 텍스처를 해제할 때 set을 pool로 돌려준 뒤 image view·image를 해제합니다.

Vulkan 백엔드는 `VulkanDevice`에 pipeline별 `VkPipelineLayout`을 기억해 두고 `bindDescriptorSet()`에서 해당 layout으로 `vkCmdBindDescriptorSets`를 호출합니다.

현재 ScenePass는 set 0에 프레임 공통 uniform, set 1에 base color 텍스처·재질, set 2에 그림자 파라미터와 그림자 맵, set 3에 후처리 gain, set 4에 다중 간접 오브젝트 레코드, set 5에 IBL 환경 샘플러(irradiance·pre-filtered cubemap, BRDF LUT)를 둡니다.
set별 수명과 실제 bind 순서는 [passes/scene-pass.md](../03-pipeline/passes/scene-pass.md), 텍스처 업로드 시 set 기록은 [async-asset-loading.md](../03-pipeline/async-asset-loading.md)를 보세요.

---

## 4. 정점 입력과 인스턴싱 (4-D3)

RHI의 `VertexLayout`은 정점 버퍼 binding 여러 개를 한 파이프라인에 묶을 수 있습니다.

| 구조체 | 역할 |
|---|---|
| `VertexBufferBinding` | binding 번호, stride, 입력 보폭(`VertexInputRate::Vertex` 또는 `Instance`)을 정합니다. |
| `VertexAttribute` | shader location, binding 번호, offset, format을 정합니다. |
| `VertexLayout` | 파이프라인이 사용하는 binding 목록과 attribute 목록을 가집니다. |

Vulkan 백엔드의 `fillVertexInput()`은 이 목록을 `vk::VertexInputBindingDescription`과 `vk::VertexInputAttributeDescription`으로 옮깁니다.
`VertexInputRate::Instance`인 binding은 `vk::VertexInputRate::eInstance`가 되어, 정점마다가 아니라 인스턴스마다 다음 데이터로 넘어갑니다.

현재 `ScenePass`의 인스턴스 파이프라인은 binding 두 개를 씁니다.

- binding 0: 메시 정점 또는 단위 삼각형 정점, `VertexInputRate::Vertex`
- binding 1: 인스턴스 버퍼, `VertexInputRate::Instance`, stride 80바이트

인스턴스 버퍼는 `InstanceData` 배열을 그대로 담습니다.
`InstanceData`는 변환 행렬 `Mat4` 64바이트와 색 `Vec4` 16바이트, 모두 80바이트입니다.
`scene_instanced.vert`는 이 데이터를 location 3~6(변환 행렬의 네 열)과 location 7(색)으로 받습니다.
그래서 draw 호출에 `instanceCount`와 `firstInstance`를 넘기면, GPU가 인스턴스마다 다른 변환과 색으로 같은 메시를 그립니다.
슬롯 업로드와 배치별 draw 기록은 [batching-instancing.md](../03-pipeline/batching-instancing.md)에 있습니다.

### 4.1 간접 드로우 (5-B2)

`BufferUsage::Indirect`은 `VkBufferUsageFlagBits::eIndirectBuffer`로 옮겨지는 간접
draw 인수 전용 용도입니다. `BufferDesc::memoryProperty`의 기본값은
`HostVisible | HostCoherent`라서 CPU가 채우는 인수 버퍼를 별도 스테이징 없이 매핑해
복사할 수 있습니다.

`CommandEncoder`는 render pass 안에서 다음 두 명령을 기록합니다.

| API | 역할 | Vulkan 명령 |
|---|---|---|
| `drawIndirect(buffer, offset, drawCount, stride)` | 비인덱스 draw 인수 16바이트를 읽어 draw | `vkCmdDrawIndirect` |
| `drawIndexedIndirect(buffer, offset, drawCount, stride)` | 인덱스 draw 인수 20바이트를 읽어 indexed draw | `vkCmdDrawIndexedIndirect` |

두 API 모두 `buffer`가 유효한 `BufferUsage::Indirect` 버퍼여야 하고, `offset`과
`stride`는 4바이트 배수이며 `drawCount`는 1 이상이어야 합니다. 이 계약을 어기면
백엔드가 assert로 거부합니다. 간접 인수 필드 배치와 슬롯 계약은 Renderer 설계의
[§5.8 간접 버퍼 계약과 업로드](renderer.md)와
[ScenePass 상세](../03-pipeline/passes/scene-pass.md)에 있습니다.

---

## 5. Vulkan 백엔드

실제 Vulkan 호출은 `src/nxt/graphics/backends/vulkan/`에 있습니다.

| 하위 폴더 | 내용 |
|---|---|
| `resource/` | 버퍼, 이미지, 셰이더, 파이프라인, sampler, descriptor 생성 |
| `frame/` | 명령 버퍼, 스와프체인, 프레임 자원 |
| `core/` | Vulkan 인스턴스, 디바이스 초기화 |

---

## 6. 검증 레이어 (Validation Layer)

개발 시 `VK_LAYER_KHRONOS_validation`을 활성화합니다.

- 잘못된 Vulkan API 호출을 경고로 알려줌
- GPU 자원 누수(VkBuffer, VkCommandBuffer 등)를 감지
- 2-A7 검증 시 종료 후 자원 누수가 없는지 확인하는 데 사용

---

## 7. 장치 손실·OOM 정리 정책 (4-D5)

### 7.1 생성·할당 실패

- RHI factory는 Vulkan 생성·할당 실패를 `VK_CHECK`/assert로 즉시 실패시킨다.
  factory 안에서 부분 생성한 layout·render pass 같은 자원은 실패 경로에서 정리한다.
- `InstanceUploader`처럼 선택 경로가 실패를 값으로 돌려주는 곳은 빈 뷰를 반환하고,
  렌더러는 per-object 경로로 폴백한다. 실패한 슬롯 버퍼는 즉시 해제한다.

### 7.2 런타임 장치 손실·OOM

- 현재는 `VK_ERROR_DEVICE_LOST`·`VK_ERROR_OUT_OF_*`를 복구하지 않는다.
  새 프레임 제출·업로드·캡처 요청을 중단하고 오류를 로그로 남긴 뒤 프로세스를 종료한다.
- device를 재생성하거나 GPU 자원을 재업로드하지 않는다. device lost 상태에서는
  `waitIdle()`·fence 대기 같은 GPU 호출이 실패할 수 있으므로 정상 종료용 GPU 호출에 의존하지 않는다.
- 호스트 메모리와 컨테이너 소유권은 각 객체의 소멸자로 정리하고, GPU 자원은 드라이버가 회수한다.

### 7.3 정상 종료 순서

1. AssetLoader를 정지해 비동기 로딩·업로드와 예약 GPU 슬롯 정리를 멈춘다.
2. FrameLoop를 파괴해 fence를 기다리고 `device.waitIdle()` 뒤 지연 삭제 목록을 flush한다.
3. Scheduler worker를 정지·join한다.
4. Renderer를 파괴해 mesh·texture·pass pipeline·descriptor·instance slot·shadow 자원을 해제한다.
5. Swapchain → Device → Instance/Surface → Window 순으로 파괴한다.

`Renderer`는 디바이스보다 먼저, `FrameLoop`은 swapchain과 디바이스보다 먼저 파괴되어야 한다.
자세한 4-D5 검증 결과는 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md)에 있다.

---

## 8. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/graphics/rhi/rhi.hpp` | RHI 인터페이스 선언 |
| `src/nxt/graphics/rhi/common/enums.hpp` | `BufferUsage::Indirect`·`ImageUsage`·기타 enum |
| `src/nxt/graphics/rhi/resource/buffer.hpp` | 버퍼 기술과 memory property 계약 |
| `src/nxt/graphics/rhi/resource/image.hpp` | 이미지·이미지 뷰 기술과 배열 레이어·cubemap 계약 (5-D1) |
| `src/nxt/graphics/rhi/frame/command_buffer.hpp` | `CommandEncoder` draw·간접 draw·복사·배리어 계약 |
| `src/nxt/graphics/rhi/resource/sampler.hpp` | Sampler 생성·해제 |
| `src/nxt/graphics/rhi/resource/descriptor.hpp` | descriptor set layout·pool·set |
| `src/nxt/graphics/rhi/core/device_features.hpp` | DeviceFeatures 기능·한계·큐 판정 (5-A0) |
| `src/nxt/graphics/rhi/core/device.hpp` | QueueRole·QueueInfo·역할별 Device 큐 계약 (5-C1) |
| `src/nxt/engine/features/device_features.hpp` | 기능 판정 로그·리포트 문자열 (5-A0) |
| `apps/sandbox/feature_report.cpp` | `--feature-report` JSON 출력 (5-A0) |
| `src/nxt/graphics/backends/vulkan/` | Vulkan 백엔드 구현 |
| `src/nxt/graphics/backends/vulkan/core/vulkan_device.cpp` | 역할별 큐 생성·폴백·대기 (5-C1) |
| `src/nxt/graphics/backends/vulkan/frame/vulkan_command_buffer.cpp` | `vkCmdDrawIndirect`·`vkCmdDrawIndexedIndirect` 번역 (5-B2), 역할별 제출 (5-C1) |
| `src/nxt/graphics/backends/vulkan/frame/vulkan_render_pass.hpp` / `.cpp` | Vulkan render pass·framebuffer 캐시 키와 생성 헬퍼 (백엔드 내부) |

---

## 9. 장치 기능 탐지와 폴백 (5-A0)

`DeviceFeatures`(`rhi/core/device_features.hpp`)는 디바이스 생성 시 선택한 물리
디바이스의 선택 기능 비트·한계·queue family를 한 번 조회해 캐시한 값이다.
`Device::features()`가 이 값을 돌려주고, Engine은 시작 로그에
`device features: ...` 한 줄로 남긴다.
`--feature-report PATH`는 같은 값을 JSON으로 쓰고 종료하며, `--report-json`의
`device` 객체와 `deviceFeatures` 문자열도 같은 구조·설명 문자열을 쓴다.

### 9.1 조회 필드

| 필드 | Vulkan 출처 | 용도 |
|---|---|---|
| `deviceName`, `apiVersion` | `VkPhysicalDeviceProperties` | 로그·리포트의 장치 식별 |
| `descriptorIndexing` | `VkPhysicalDeviceVulkan12Features::descriptorIndexing` | bindless 힙(5-A1·5-A2) |
| `drawIndirect` | Vulkan 1.0 core 필수 기능(기능 비트 없음) | 간접 드로우(5-B) |
| `drawIndirectCount` | Vulkan 1.2 feature / device feature 활성화 결과 | GPU 컬링·다중 간접 draw(5-C4, 5-C5) |
| `shaderDrawParameters` | Vulkan 1.1 feature 활성화 결과 | 다중 간접 scene 셰이더 `gl_DrawIDARB`(5-C5) |
| `timestamp` | 선택한 그래픽스 queue family의 `timestampValidBits != 0` | GPU timestamp query |
| `maxPerStageDescriptorSamplers` / `...SampledImages` / `...UniformBuffers` / `...StorageBuffers` / `...StorageImages` | `VkPhysicalDeviceLimits` | bindless 힙 상한(5-A1) |
| `graphicsQueueFamily` | 디바이스 생성 시 선택한 family | 그래픽스·present 제출 |
| `dedicatedComputeQueueFamily` | 그래픽스가 아닌 compute family | 비동기 컴퓨트(5-C) |
| `dedicatedTransferQueueFamily` | 그래픽스·compute가 아닌 transfer family | 전용 transfer(5-C) |

### 9.2 지원 표와 폴백 경로

로그·리포트의 `...Fallback` / `fallback` 값은 미지원으로 판정됐을 때 실제 경로가
내려가는 곳이다. 지원 여부와 무관하게 같은 정책 키를 남겨 로그·JSON·문서의
이름을 맞춘다.

| 기능 | 판정 필드 | 로그 키 | 지원 시 | 미지원 폴백 |
|---|---|---|---|---|
| bindless descriptor | `descriptorIndexing` | `bindless` | bindless 힙 사용(5-A1~) | `per-object-descriptor` (재질별 descriptor set 바인딩) |
| 간접 드로우 | `drawIndirect` | `indirect` | 간접 버퍼 draw(5-B) | `per-object-draw` (개별 draw) |
| GPU timestamp | `timestamp` | `timestamp` | timestamp query | `cpu-timer` (fence 대기 근사) |
| GPU 컬링 | `supportsGpuCull()` — `drawIndirect && drawIndirectCount` | `gpuCull` | GPU 컬링 경로(5-C4) | `per-object-cull` |
| 다중 간접 draw | `supportsMultiIndirect()` — `supportsGpuCull() && shaderDrawParameters` | `multiIndirect` | 다중 간접 구간 제출(5-C5) | `single-indirect` (5-B/5-C4 경로) |
| 비동기 컴퓨트 | `dedicatedComputeQueueFamily` | `asyncCompute` | 전용 compute 큐(5-C) | `graphics-queue` |
| 전용 transfer | `dedicatedTransferQueueFamily` | `transferQueue` | 전용 transfer 큐(5-C) | `graphics-queue` |

### 9.3 WSLg/dzn 제약 범위

- WSLg 기본 ICD `dzn`은 비conformant Vulkan 구현으로 경고를 남긴다. 이 환경을
  포함한 모든 드라이버에서 기능 판정은 드라이버가 보고한 값을 그대로 쓴다.
- `descriptorIndexing` 미지원으로 판정되면 bindless는 켜지 않고
  `per-object-descriptor`로 내려간다. 지원 판정에 따라 bindless, 간접/GPU 컬링,
  다중 간접, 비동기 compute/transfer 경로가 선택된다.
- 전용 compute/transfer family가 없거나 `timestamp`가 없으면 각각
  `graphics-queue`, `cpu-timer` 폴백을 사용한다.
- 알려진 dzn 제약은 현재도 유지된다: `present=immediate`는 `fifo`로 폴백하고,
  `B8G8R8A8_SRGB` offscreen 문제는 [issues/0002](../../issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md)와
  offscreen 형식 회피로 처리한다.
- 실제 판정값은 `./build/gcc/apps/sandbox/sandbox --feature-report <path>` 또는
  시작 로그의 `device features:` 줄로 확인한다.

---

## 10. 큐 계약 (5-C1)

RHI는 그래픽스·compute·transfer 역할을 `QueueRole`로 구분하고, 역할별 큐 핸들과
family·index·전용/폴백 여부를 `QueueInfo`로 노출한다.
`Device`는 기존 `graphicsQueue()`·`presentQueue()`를 유지하면서 `queue(role)`,
`computeQueue()`, `transferQueue()`, `queueInfo(role)`, `waitQueueIdle(role)`을 제공한다.
기본 구현은 전용 큐가 없는 단일 큐 장치를 가정해 그래픽스 큐와 `fallback=true`로 내려간다.

`SubmitDesc`에는 `queueRole`(기본 `QueueRole::Graphics`)이 있고, fence 제출에는
역할을 받는 오버로드가 있다. Vulkan 백엔드는 `desc.queueRole`에 해당하는 큐로 제출하고
wait semaphore가 기다릴 파이프라인 단계를 역할에 맞춘다.

| 역할 | wait stage | 비고 |
|---|---|---|
| `Graphics` | `ColorAttachmentOutput \| Transfer` | 기존 acquire/present 경로 유지 |
| `Compute` | `ComputeShader` | 전용 family 없으면 그래픽스 큐로 폴백 |
| `Transfer` | `Transfer` | 전용 family 없으면 그래픽스 큐로 폴백 |

Vulkan `VulkanDevice`는 디바이스 생성 전에 기능을 조회해 그래픽스 family와 전용
compute/transfer family의 `VkDeviceQueueCreateInfo`를 만든다. 전용 family가 없는 역할은
그래픽스 큐 핸들을 그대로 쓰며 `queueInfo()`가 `fallback=true`를 돌려준다.
5-C2부터 역할별 family에 맞는 `VkCommandPool`을 만들고, 전용 family가 없는 역할의
`commandPool(role)`은 그래픽스 pool로 폴백한다. `createCommandBuffer(device, role)`와
`destroyCommandBuffer(device, cb, role)`가 이 pool을 사용하며, 기존 1인자 오버로드는
그래픽스 역할로 위임한다.
전용 family가 하나 이상 있으면 RHI가 만드는 buffer와 image를 공유 family 목록으로
`VK_SHARING_MODE_CONCURRENT` 생성해 업로드 큐와 그래픽스 큐가 ownership transfer 없이
같은 자원에 접근한다. `createTimestampQueryPool(device, count, role)`은 역할별 family의
`timestampValidBits`를 확인한다.
업로드 큐는 `submit(device, cb, fence, queueRole, signalSemaphore)`로 완료 세마포어를
신호하고, 그래픽스 제출은 `SubmitDesc::uploadWaitSemaphore`를 `AllCommands` 단계에서
추가 대기한다. 업로드가 없는 프레임은 세마포어를 무효 핸들로 넘긴다.

Engine은 `RenderFeatures::asyncCompute`·`transferQueue`(기본 off)를 요청받으면 장치 지원을
확인하고, 미지원 요청은 경고 후 끈 유효 기능으로 실행한다.
샌드박스는 `--async-compute on|off`, `--transfer-queue on|off`로 같은 경로를 비교하며,
벤치마크 로그와 JSON(`queueMs`, `uploadCpuMs`, `uploadGpuMs`)은 acquire 대기와 업로드
슬롯 fence 대기를 합친 `queue wait`, 업로드 CPU/GPU 시간을 기록한다.

## 5-C3 storage image와 compute wait

RHI descriptor는 `DescriptorType::StorageImage`와 `updateStorageImage()`를 지원한다. `SubmitDesc::computeWaitSemaphore`는 그래픽스 submit이 compute 제출 완료를 `AllCommands` 단계에서 기다리게 한다. compute 제출은 `submit(device, cb, fence, queueRole, signalSemaphore)`로 완료 세마포어를 신호한다. compute 타임스탬프는 선택된 queue role의 timestamp query pool로 측정한다.

## 5-C4 drawIndirectCount

RHI `CommandEncoder`에 `drawIndirectCount`/`drawIndexedIndirectCount`를 추가하고 Vulkan core 명령으로 번역한다. `DeviceFeatures::drawIndirectCount`는 Vulkan 1.2 feature 조회와 device feature 활성화 결과를 반영하며, 미지원 환경은 GPU 컬링을 CPU 경로로 폴백한다.

## 5-C5 DrawIndex와 다중 간접 제출

Vulkan 1.1 `shaderDrawParameters` feature를 조회·활성화해 `gl_DrawIDARB`(SPIR-V `DrawIndex`)를 사용하는 scene 셰이더를 지원한다. RHI `PipelineStage::VertexShader`를 추가해 compute가 작성한 오브젝트 레코드 storage buffer를 버텍스 셰이더 읽기 단계로 배리어한다. 구간별 `drawIndirectCount`/`drawIndexedIndirectCount`와 `drawCount > 1` 간접 제출로 다중 draw를 한 명령에 묶는다.

## 5-D1 cubemap과 배열 레이어

정적 IBL cubemap과 스카이박스를 위해 RHI 이미지·복사·배리어가 배열 레이어와 cubemap을 지원한다.

- `ImageDesc::arrayLayers`(기본 1)와 `ImageDesc::cubemap`(기본 false)을 추가했다. Vulkan `createImage()`는 `arrayLayers`를 그대로 쓰고, `cubemap=true`이면 `VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT`를 켠다. cubemap은 `arrayLayers == 6`이고 extent가 정사각형이어야 하며 아니면 assert로 거부한다.
- `ImageViewDesc::baseArrayLayer`·`arrayLayerCount`(기본 0·1)와 `cubemap`을 추가했다. cubemap view는 `arrayLayerCount == 6`이어야 하고 `VkImageViewType::eCube`를 쓰며, subresource range에 시작 레이어와 레이어 수를 반영한다.
- `BufferImageCopy`와 `ImageBarrier`에 `baseArrayLayer`·`layerCount`(기본 0·1)를 추가했다. Vulkan 백엔드의 buffer↔image copy와 image barrier가 이 레이어 범위를 그대로 쓰고 `layerCount > 0`을 assert로 검사한다. 그래서 `IBLProbe`는 큐브맵 6면 storage 뷰를 만들고(5-D3), 그래프 배리어도 큐브맵의 밉 체인·6면 전체를 한 번에 transition할 수 있다.
- sampler는 기존 `createSampler()`와 `updateCombinedImageSampler()`를 그대로 써서 `samplerCube`/`sampler2D` binding을 채운다. `IBLProbe`는 Linear/ClampToEdge sampler 두 개(cubemap용 mipmap Linear, BRDF LUT용 Nearest)를 쓰며, set과 binding 배치는 [scene-pass.md](../03-pipeline/passes/scene-pass.md)와 [environment-pass.md](../03-pipeline/passes/environment-pass.md)에 있다.
