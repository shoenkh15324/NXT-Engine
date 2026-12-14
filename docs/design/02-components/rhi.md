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

---

## 4. Vulkan 백엔드

실제 Vulkan 호출은 `src/nxt/graphics/backends/vulkan/`에 있습니다.

| 하위 폴더 | 내용 |
|---|---|
| `resource/` | 버퍼, 이미지, 셰이더, 파이프라인, sampler, descriptor 생성 |
| `frame/` | 명령 버퍼, 스와프체인, 프레임 자원 |
| `core/` | Vulkan 인스턴스, 디바이스 초기화 |

---

## 5. 검증 레이어 (Validation Layer)

개발 시 `VK_LAYER_KHRONOS_validation`을 활성화합니다.

- 잘못된 Vulkan API 호출을 경고로 알려줌
- GPU 자원 누수(VkBuffer, VkCommandBuffer 등)를 감지
- 2-A7 검증 시 종료 후 자원 누수가 없는지 확인하는 데 사용

---

## 6. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/graphics/rhi/rhi.hpp` | RHI 인터페이스 선언 |
| `src/nxt/graphics/rhi/resource/sampler.hpp` | Sampler 생성·해제 |
| `src/nxt/graphics/rhi/resource/descriptor.hpp` | descriptor set layout·pool·set |
| `src/nxt/graphics/backends/vulkan/` | Vulkan 백엔드 구현 |
