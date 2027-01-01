# ComputePass 상세

`ComputePass`는 후처리용 gain 이미지를 프레임 슬롯별로 소유하고, 매 프레임 compute dispatch로 채우는 패스입니다.

---

## 1. 역할과 개요

- **목적**: 1x1 RGBA32F gain 이미지에 **중립 값 1.0**을 기록해, compute → 그래픽스 main 패스 사이의 실제 리소스 의존성과 배리어 경로를 만든다 (5-C3)
- **입력**: 없음 (리소스를 읽지 않음)
- **출력**: `computeOutput` — `StorageWrite` (R32G32B32A32_SFLOAT 1x1 이미지, 프레임 슬롯별)
- **도메인**: `Compute` (compute encoder에 기록)

현재 gain 값은 항상 중립(1.0)이므로 `ScenePass`의 출력은 변하지 않지만, compute 패스 생산 → `StorageWrite → Sampled` 배리어 → set 3 소비라는 전체 경로가 매 프레임 실제로 동작합니다.
5-D의 tonemap/bloom 입력 확장 시 이 이미지에 실제 계산값을 기록할 수 있습니다.

---

## 2. 그래프 선언

`Renderer::buildGraph()`에서 `ComputePass::enabled()`가 true일 때만 선언됩니다.

```cpp
if (computePass_.enabled()) {
    const auto computeOutput = graph.importResource(
        "computeOutput",
        computePass_.outputView(context.frameIndex),
        computePass_.outputFormat(),
        ResourceUsage::Sampled,
        ResourceUsage::Sampled
    );
    if (computeOutput.has_value()) {
        result.computeOutputResource = *computeOutput;
        (void)computePass_.declare(
            graph, *computeOutput,
            [this](rhi::CommandEncoder& encoder, const FrameContext& frameContext, const PassResources&) {
                computePass_.record(encoder, frameContext.frameIndex);
                computeQueue_.noteDispatch();
            });
    }
}
```

**선언 조건**: `ComputePass::enabled()`가 true일 때
**리소스**: `computeOutput` — `StorageWrite` (생산자), `Sampled` (소비자: ScenePass set 3)

---

## 3. 파이프라인

### 3.1 셰이더

- **Vertex**: 없음 (compute shader만 사용)
- **Fragment**: 없음
- **Compute**: `shaders/compute/postprocess_gain.comp`

### 3.2 파이프라인 생성

`ComputePass` 생성자는 셰이더·descriptor·gain 이미지를 한 번에 만들고, 첫 프레임 전에 모든 슬롯의 gain을 1.0으로 초기화합니다.

- `storageLayout_` (set 0, StorageImage, compute stage) — compute dispatch가 gain 이미지에 기록
- `sampledLayout_` (set 0, CombinedImageSampler, fragment stage) — `ScenePass`의 set 3로 노출되는 읽기 전용 뷰
- 프레임 슬롯(`kFrameUniformSlots` = 16)마다 gain image·view·storage set·sampled set을 생성
- `initializeOutput()`이 첫 프레임 전에 모든 슬롯을 dispatch로 1.0으로 채우고 `ShaderReadOnlyOptimal`로 전이해, 그래프의 `initialUsage=Sampled` 전제와 실제 layout을 일치시킴

### 3.3 파이프라인 레이아웃

compute 파이프라인의 descriptor set은 하나뿐입니다.

| Set | Binding | 리소스 | 크기 |
|-----|---------|--------|------|
| 0 | 0 | `StorageImage` (gain 출력, writeonly) | R32G32B32A32_SFLOAT 1x1 |

`FrameUniforms`는 사용하지 않습니다. push constant도 없습니다.

---

## 4. 기록

`record()`는 compute encoder에 dispatch를 기록합니다.

```cpp
void ComputePass::record(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const {
    if (!enabled_) {
        return;
    }
    encoder.setComputePipeline(pipeline_);
    encoder.bindDescriptorSet(storageSets_[slotForFrame(frameIndex)], 0);
    encoder.dispatch(1, 1, 1);
}
```

**Dispatch 크기**: 1x1x1 (gain 이미지는 1x1 픽셀)

---

## 5. 게인 기록 (셰이더)

`postprocess_gain.comp`는 상수 중립 값 1.0을 기록합니다.

```glsl
#version 450

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

// 5-C3: 프레임 후처리 gain(중립 1.0)을 저장한다.
// 5-D에서 tonemap/bloom LUT 등 실제 후처리 입력으로 확장한다.
layout(set = 0, binding = 0, rgba32f) uniform writeonly image2D uPostProcessGain;

void main() {
    imageStore(uPostProcessGain, ivec2(0, 0), vec4(1.0, 1.0, 1.0, 1.0));
}
```

**입력**: 없음 (push constant·uniform 없음)
**출력**: `uPostProcessGain` (RGBA32F 1x1) — 중립 gain 1.0

---

## 6. 동기화 및 큐

### 6.1 Compute 큐

`ComputePass`는 `ComputeQueue`를 통해 compute 전용 큐에 dispatch합니다.

```cpp
// Renderer::record()에서
rhi::CommandEncoder* computeEncoder = nullptr;
if (computePass_.enabled() || indirectGpuWriter_.enabled()) {
    computeEncoder = computeQueue_.beginEncoder();
    // ...
    if (computeEncoder != nullptr) {
        (void)computePass_.declare(graph, *computeOutput, [this](...){
            computePass_.record(encoder, frameContext.frameIndex);
            computeQueue_.noteDispatch();
        });
    }
}
```

### 6.2 동기화

- **제출**: `ComputeQueue`가 compute command buffer를 제출
- **대기**: 그래픽스 큐는 `SubmitDesc::computeWaitSemaphore`로 compute 완료를 대기
- **타임스탬프**: `ComputeQueue`가 compute GPU 시간 측정

```mermaid
sequenceDiagram
    participant Graphics as Graphics Queue
    participant Compute as Compute Queue
    participant Renderer as Renderer::record
    
    Renderer->>Compute: computeEncoder.begin()
    Renderer->>Compute: computePass.record()
    Compute-->>Renderer: computeSemaphore
    Renderer->>Graphics: submit(waitSemaphores=[computeSemaphore])
    Graphics->>Graphics: ScenePass reads gain (set 3)
```

---

## 7. 리소스 수명

| 리소스 | 생성 | 소멸 |
|--------|------|------|
| Compute pipeline | ComputePass 생성 시 | ComputePass `destroy()` |
| Storage/sampled set layout·pool | ComputePass 생성 시 | ComputePass `destroy()` |
| Gain image·view (16슬롯) | ComputePass 생성 시 (persistent) | ComputePass `destroy()` |
| Storage/sampled descriptor set (16슬롯) | ComputePass 생성 시 1회 기록 | ComputePass `destroy()` |

gain 이미지는 **persistent** 자원입니다. 그래프에는 `importResource("computeOutput", ..., Sampled, Sampled)`로 가져오며, `TransientPool`이 만드는 transient 자원이 아닙니다. 프레임마다 새로 만들지 않으므로 `transientBytes` 통계에 포함되지 않습니다.

---

## 8. 옵션 및 제어

| 옵션 | 기본값 | 설명 |
|------|--------|------|
| `--async-compute on|off` | off | 전용 compute 큐 사용 여부 |
| `--postprocess on|off` | on | PostProcessPass 활성화 시 ComputePass 자동 활성화 |

`--async-compute on`일 때만 전용 compute 큐를 사용하며, off면 graphics 큐로 폴백합니다.

---

## 9. 핵심 코드

| 파일 | 역할 |
|------|------|
| `src/nxt/renderer/passes/postprocess/compute_pass.hpp` | ComputePass 선언 |
| `src/nxt/renderer/passes/postprocess/compute_pass.cpp` | ComputePass 구현 |
| `src/nxt/renderer/compute/compute_queue.hpp` | ComputeQueue 선언 |
| `src/nxt/renderer/compute/compute_queue.cpp` | ComputeQueue 구현 |
| `shaders/compute/postprocess_gain.comp` | 게인 계산 compute 셰이더 |

---

## 10. 검증

- **정확성**: gain 값이 중립 1.0으로 기록되는지, NaN/Inf 없는지 검증
- **성능**: compute GPU 시간 `computeGpu`로 측정, `queueWait`로 동기화 오버헤드 측정
- **정합성**: ScenePass가 set 3 binding 0으로 gain을 올바르게 읽는지 검증
- **그래프 순서**: `graph order: compute,shadow,sky,scene,grid,copy` 로그로 compute가 main 패스보다 앞인지 확인 (5-C3 검증)

---

## 11. 한계 및 향후 개선

- **현재**: 중립 gain 1.0 기록만 수행 — 패스 인프라·배리어·큐 동기화 검증이 목적
- **향후**: 화면 평균 밝기·히스토그램 기반 auto-exposure, temporal smoothing으로 실제 gain 계산 추가 가능
- **확장**: 볼류메트릭/대기 산란 등 추가 compute 패스 확장 시 같은 인프라 재사용 가능