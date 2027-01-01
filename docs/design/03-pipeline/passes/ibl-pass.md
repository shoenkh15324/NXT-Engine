# IBL 생성 패스 상세 (5-D3)

GPU에서 정적 환경 맵으로부터 irradiance map, pre-filtered environment map, BRDF LUT를 생성하는 compute 패스들입니다.

---

## 1. 개요

`IBLProbe`는 Renderer 생성 시 persistent IBL 리소스를 생성하고, 첫 프레임 그래프에서 GPU compute 패스로 픽셀 데이터를 한 번 생성합니다. 이후 프레임에서는 생성된 리소스를 `Sampled`로만 읽습니다.

| 리소스 | 형식 | 크기 | 밉 레벨 | 용도 |
|--------|------|------|---------|------|
| `iblIrradiance` | `RGBA32F` | 32×32 | 1 | 확산 환경광 (irradiance) |
| `iblPrefiltered` | `RGBA32F` | 128×128 | 5 | 거친 표면 반사 (pre-filtered) |
| `iblBrdfLut` | `RGBA32F` | 512×512 | 1 | BRDF LUT (split-sum 근사) |

---

## 2. 리소스 소유 및 수명

### 2.1 소유자

`IBLProbe`가 모든 IBL 리소스를 소유합니다:
- 이미지·이미지 뷰
- 샘플러 (Linear/ClampToEdge)
- Descriptor Set Layout/Set (set 5, set 0 sky cubemap)
- Compute 파이프라인 3종 (irradiance, prefilter, brdf)

### 2.2 수명 주기

| 단계 | 동작 |
|------|------|
| Renderer 생성 | 리소스 생성 (이미지·뷰·샘플러·descriptor·파이프라인), 픽셀 데이터 없음 |
| 첫 프레임 | 그래프의 `iblIrradiance/iblPrefilter/iblBrdf` 패스가 `StorageWrite`로 픽셀 데이터 기록 |
| 2번째 프레임~ | `Sampled`로만 읽음, 생성 패스 미선언 |
| Renderer 소멸 | `iblProbe_.destroy()`로 모든 리소스 해제 |

### 2.3 첫 프레임 생성 플래그

```cpp
bool iblGenerated_ = false;  // Renderer 멤버

// Renderer::record()에서
if (iblProbe_.ready() && !iblGenerated_) {
    iblProbe_.recordGenerationFromUndefined(encoder);
    iblGenerated_ = true;
}
```

---

## 3. 그래프 선언

`Renderer::buildGraph()`에서 IBL 리소스가 준비되고 첫 프레임일 때만 선언됩니다.

### 3.1 리소스 import (첫 프레임)

```cpp
const bool generateIbl = !iblGenerated_;
const ResourceUsage iblInitialUsage = generateIbl ? ResourceUsage::Undefined : ResourceUsage::Sampled;
const std::optional<ResourceUsage> iblFinalUsage =
    generateIbl ? std::optional<ResourceUsage>{ResourceUsage::Sampled} : std::nullopt;

const auto iblIrradiance = graph.importResource("iblIrradiance", iblProbe_.irradianceView(), kIblFormat,
                                                iblInitialUsage, iblFinalUsage, 1, kIblCubemapFaceCount);
const auto iblPrefiltered = graph.importResource("iblPrefiltered", iblProbe_.prefilteredView(), kIblFormat,
                                                 iblInitialUsage, iblFinalUsage, iblProbe_.prefilterMipLevels(), kIblCubemapFaceCount);
const auto iblBrdfLut = graph.importResource("iblBrdfLut", iblProbe_.brdfLutView(), kIblFormat,
                                             iblInitialUsage, iblFinalUsage);
```

- **첫 프레임**: `initialUsage = Undefined`, `finalUsage = Sampled` → `Undefined → StorageWrite → Sampled` 전이
- **이후 프레임**: `initialUsage = Sampled`, `finalUsage = null` → `Sampled` 읽기만 선언

### 3.2 패스 선언

```cpp
if (iblIrradiance.has_value() && iblPrefiltered.has_value() && iblBrdfLut.has_value()) {
    SceneIblReads reads;
    reads.irradiance = *iblIrradiance;
    reads.prefiltered = *iblPrefiltered;
    reads.brdfLut = *iblBrdfLut;
    iblReads = reads;
    result.iblIrradiance = *iblIrradiance;
    result.iblPrefiltered = *iblPrefiltered;
    result.iblBrdfLut = *iblBrdfLut;
    result.iblGenerationPending = true;

    // 그래픽스 encoder에 render pass 밖 dispatch로 기록
    (void)graph.addPass(PassDesc{
        .name = "iblIrradiance",
        .domain = PassDomain::Graphics,
        .reads = {},
        .writes = {ResourceAccess{.resource = *iblIrradiance, .usage = ResourceUsage::StorageWrite}},
        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext&, const PassResources&) {
            iblProbe_.recordIrradiancePass(encoder);
        },
    });
    (void)graph.addPass(PassDesc{
        .name = "iblPrefilter",
        .domain = PassDomain::Graphics,
        .reads = {},
        .writes = {ResourceAccess{.resource = *iblPrefiltered, .usage = ResourceUsage::StorageWrite}},
        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext&, const PassResources&) {
            iblProbe_.recordPrefilterPass(encoder);
        },
    });
    (void)graph.addPass(PassDesc{
        .name = "iblBrdf",
        .domain = PassDomain::Graphics,
        .reads = {},
        .writes = {ResourceAccess{.resource = *iblBrdfLut, .usage = ResourceUsage::StorageWrite}},
        .callback = [this](rhi::CommandEncoder& encoder, const FrameContext&, const PassResources&) {
            iblProbe_.recordBrdfPass(encoder);
        },
    });
}
```

**패스 순서**: `iblIrradiance` → `iblPrefilter` → `iblBrdf` → `sky` → `scene` (의존성에 따라 자동 정렬)

---

## 4. 각 패스 상세

세 셰이더 모두 **입력 cubemap을 샘플링하지 않습니다**. 절차적 환경 복사휘도 `environmentRadiance(dir)`를 셰이더 안에서 직접 계산하고, CPU 참조 구현(`src/nxt/assets/ibl/ibl_probe_data.cpp`)과 같은 수식을 씁니다 (태양 성분 없음). 큐브맵 면은 workgroup z차원이 아니라 **push constant의 `face` 값**으로 구분하고, `IBLProbe`가 면마다(밉마다) dispatch를 기록합니다.

### 4.1 Irradiance 패스 (`ibl_irradiance.comp`)

**목적**: 절차적 환경을 코사인 가중 적분해 diffuse irradiance map 생성

```glsl
// ibl_irradiance.comp (핵심 부분)
layout(local_size_x = 4, local_size_y = 4, local_size_z = 1) in;
layout(set = 0, binding = 0, rgba32f) uniform writeonly image2D uIrradiance;

layout(push_constant) uniform Params {
    uint sampleCount; // 적분 샘플 수
    uint extent;      // 한 면의 해상도
    uint face;        // 이 dispatch가 기록하는 큐브맵 면
    uint enabled;     // 0이면 0을 기록해 --ibl off의 zero cubemap을 만든다.
} params;

void main() {
    // face/u/v → world 방향 복원 후 절차적 환경 샘플링·적분
    // Hammersley(low-discrepancy) 샘플링으로 반구를 훑고
    // environmentRadiance(dir) * cos 가중치를 sampleCount회 누적
    ...
    imageStore(uIrradiance, ivec2(id.xy), vec4(irradiance, 1.0));
}
```

- **Workgroup**: 4×4×1, 면마다 dispatch (면은 push constant `face`)
- **입력**: 없음 — 절차적 `environmentRadiance()`를 셰이더에서 직접 계산
- **출력**: `uIrradiance` (32×32×6 면, RGBA32F)
- `enabled=0`이면 0을 기록해 `--ibl off`의 zero cubemap을 만든다

### 4.2 Prefilter 패스 (`ibl_prefilter.comp`)

**목적**: roughness별 pre-filtered environment map 생성 (GGX importance sampling, mip chain)

```glsl
// ibl_prefilter.comp (핵심 부분)
layout(local_size_x = 4, local_size_y = 4, local_size_z = 1) in;
layout(set = 0, binding = 0, rgba32f) uniform writeonly image2D uPrefiltered;

layout(push_constant) uniform Params {
    uint sampleCount;
    uint extent;      // 이 밉의 한 면 해상도
    uint face;        // 큐브맵 면
    uint enabled;
    float roughness;  // 이 밉의 roughness
} params;
```

- **Workgroup**: 4×4×1, **밉마다·면마다** dispatch (roughness와 face는 push constant)
- **입력**: 없음 — 절차적 `environmentRadiance()` + GGX importance sampling
- **출력**: `uPrefiltered` (128×128×6, 5 mip levels, RGBA32F)
- 그래프 패스 하나가 밉 체인 전체를 기록한다

### 4.3 BRDF LUT 패스 (`ibl_brdf.comp`)

**목적**: Split-sum approximation용 BRDF LUT 생성 (N·V, roughness → scale/bias)

```glsl
// ibl_brdf.comp (핵심 부분)
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(set = 0, binding = 0, rgba32f) uniform writeonly image2D uBrdfLut;

layout(push_constant) uniform Params {
    uint sampleCount;
    uint size;     // LUT 한 변의 해상도
    uint enabled;  // 0이면 0을 기록한다.
} params;

void main() {
    // x=NdotV, y=roughness(최소 0.04), GGX importance sampling으로
    // scale = Σ(1-F)·G·V, bias = Σ F·G·V를 적분
    ...
    imageStore(uBrdfLut, ivec2(id.xy), vec4(scale, bias, 0.0, 1.0));
}
```

- **Dispatch**: 64×64 workgroup (512×512 LUT)
- **출력**: `uBrdfLut` (512×512, RGBA32F, .rg = scale/bias)

---

## 5. 셰이더 계약 검증

`IBLProbe` 생성 시 SPIR-V 계약을 검증합니다:

| 패스 | 정점/컴퓨트 | 확인 사항 |
|------|-------------|-----------|
| irradiance | compute | entry point `main`, workgroup 4×4×1, set 0 binding 0 writeonly rgba32f image2D |
| prefilter | compute | entry point `main`, workgroup 4×4×1, set 0 binding 0 writeonly rgba32f image2D |
| brdf | compute | entry point `main`, workgroup 8×8×1, set 0 binding 0 writeonly rgba32f image2D |

세 셰이더 모두 push constant `Params` 블록을 쓰며, `sampleCount`·면·밉·활성 플래그를 이 블록으로 전달합니다.

---

## 6. 리소스 포맷 및 레이아웃

### 6.1 이미지 포맷

```cpp
static constexpr rhi::Format kIblFormat = rhi::Format::R32G32B32A32_SFLOAT;
```

모든 IBL 리소스는 `RGBA32F` (HDR 환경광 지원)

### 6.2 Descriptor Sets

| Set | Binding | 리소스 | 용도 |
|-----|---------|--------|------|
| 5 | 0 | `uIrradianceMap` (samplerCube) | ScenePass diffuse IBL |
| 5 | 1 | `uPrefilteredMap` (samplerCube) | ScenePass specular IBL |
| 5 | 2 | `uBrdfLut` (sampler2D) | ScenePass BRDF LUT |
| 0 (sky) | 0 | `uEnvironmentMap` (samplerCube) | EnvironmentPass cubemap sky |

### 6.3 Sampler

```cpp
// IBL용 공통 sampler
rhi::SamplerDesc{
    .magFilter = rhi::Filter::Linear,
    .minFilter = rhi::Filter::Linear,
    .mipmapMode = rhi::SamplerMipmapMode::Linear,
    .addressModeU = rhi::SamplerAddressMode::ClampToEdge,
    .addressModeV = rhi::SamplerAddressMode::ClampToEdge,
    .addressModeW = rhi::SamplerAddressMode::ClampToEdge,
}
```

---

## 7. 첫 프레임 생성 비용

| 리소스 | 생성 시간 (GPU) | 메모리 |
|--------|----------------|--------|
| irradiance (32²×1밉) | ~0.127 ms | 1.52 MiB |
| prefiltered (128²×5밉) | ~0.452 ms | 6.09 MiB |
| BRDF LUT (512²) | ~0.001 ms | ~1.0 MiB |
| **총계** | **~0.45 ms** | **~6.09 MiB** |

- 첫 프레임만 발생, 이후 프레임 `iblGpu` = 0.001 ms (읽기만)
- `ResourceSnapshot` stress에서 300프레임 동안 메모리 고정 확인

---

## 8. 옵션 및 제어

| 옵션 | 기본값 | 설명 |
|------|--------|------|
| `--ibl on|off` | on | IBL 활성화 |
| `--ibl-irradiance-size N` | 32 | irradiance cubemap 해상도 |
| `--ibl-prefilter-size N` | 128 | pre-filtered cubemap 밉 0 해상도 |
| `--ibl-prefilter-mips N` | 5 | pre-filtered mip 레벨 수 |
| `--ibl-brdf-size N` | 512 | BRDF LUT 해상도 |
| `--skybox procedural|cubemap|off` | cubemap | skybox 모드 |
| `--postprocess on|off` | on | 후처리 켜짐 시 IBL 반사 기여 포함 |

---

## 9. 핵심 코드

| 파일 | 역할 |
|------|------|
| `src/nxt/renderer/ibl/ibl_probe.hpp` | IBLProbe 선언 |
| `src/nxt/renderer/ibl/ibl_probe.cpp` | IBLProbe 구현 (리소스·파이프라인·기록) |
| `src/nxt/renderer/passes/environment/environment_pass.cpp` | sky cubemap 렌더링 |
| `shaders/ibl/ibl_irradiance.comp` | irradiance 생성 |
| `shaders/ibl/ibl_prefilter.comp` | pre-filtered cubemap 생성 |
| `shaders/ibl/ibl_brdf.comp` | BRDF LUT 생성 |
| `src/nxt/renderer/graph/renderer_graph.cpp` | 그래프 선언 (`buildGraph`) |

---

## 10. 검증

- **정확성**: 캡처 비교로 IBL on/off 품질 차이 확인 (`maxDiff=192`, 99.999% 픽셀 차이)
- **성능**: 첫 프레임 `iblGpu` 0.452ms, 이후 0.001ms
- **메모리**: 300프레임 stress에서 `iblBytes` 고정 확인
- **시각적 품질**: IBL low/default/high 해상도 비교 (`maxDiff=6` low vs default)

---

## 11. 한계 및 향후 개선

- **정적 환경만**: 동적 환경 캡처, 파라락스 수정 미지원 (Phase 5 이후)
- **태양 성분**: 절차적 환경 큐브맵에 태양 성분 없음 (방향광 GGX 스페큘러만)
- **해상도 스윕**: low(16/64/256) 품질 저하 뚜렷, high(64/256/1024) 개선 폭 작음
- **확장**: 파라락스 수정 cubemap, 동적 시간대 환경 맵, HDR 파노라마 로딩 등 Phase 6~8 후보