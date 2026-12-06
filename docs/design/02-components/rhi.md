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

---

## 3. Vulkan 백엔드

실제 Vulkan 호출은 `src/nxt/graphics/backends/vulkan/`에 있습니다.

| 하위 폴더 | 내용 |
|---|---|
| `resource/` | 버퍼, 이미지, 셰이더, 파이프라인 생성 |
| `frame/` | 명령 버퍼, 스와프체인, 프레임 자원 |
| `backend/` | Vulkan 인스턴스, 디바이스 초기화 |

---

## 4. 검증 레이어 (Validation Layer)

개발 시 `VK_LAYER_KHRONOS_validation`을 활성화합니다.

- 잘못된 Vulkan API 호출을 경고로 알려줌
- GPU 자원 누수(VkBuffer, VkCommandBuffer 등)를 감지
- 2-A7 검증 시 종료 후 자원 누수가 없는지 확인하는 데 사용

---

## 5. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/graphics/rhi/rhi.hpp` | RHI 인터페이스 선언 |
| `src/nxt/graphics/backends/vulkan/` | Vulkan 백엔드 구현 |
