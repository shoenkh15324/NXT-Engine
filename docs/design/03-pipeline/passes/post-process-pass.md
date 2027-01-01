# PostProcessPass 상세 (HDR Bloom + ACES Tonemap)

`PostProcessPass`는 HDR 렌더링 결과를 받아 bloom 추출, 가우시안 블러, ACES tonemap을 적용해 최종 swapchain 이미지에 출력하는 패스들입니다.

---

## 1. 개요

`PostProcessPass`는 4개의 서브 패스로 구성됩니다:

| 패스 | 역할 | 입력 | 출력 |
|------|------|------|------|
| `bloomExtract` | 밝은 영역 추출 (half-res) | `hdrScene` (full-res) | `bloomExtract` (half-res) |
| `bloomBlurH` | 수평 가우시안 블러 | `bloomExtract` | `bloomBlurTemp` (half-res) |
| `bloomBlurV` | 수직 가우시안 블러 | `bloomBlurTemp` | `bloomBlur` (half-res) |
| `tonemap` | ACES tonemap + bloom 합성 | `hdrScene` + `bloomBlur` | swapchain 색 부착물 |

---

## 2. 활성화 조건

`--postprocess on` (기본값)일 때만 활성화됩니다. off일 때는 기존 LDR offscreen + `CopyPass` 또는 직접 그리기 경로를 사용합니다.

```cpp
if (postProcessPass_.enabled()) {
    // bloomExtract/bloomBlurH/bloomBlurV/tonemap 패스 선언
}
```

---

## 3. 리소스 및 그래프 선언

### 3.1 Transient 리소스

PostProcessPass는 다음 transient 리소스를 생성/사용합니다:

| 리소스 | 형식 | 크기 | 용도 |
|--------|------|------|------|
| `hdrScene` | `R32G32B32A32_SFLOAT` | full-res | HDR 씬 색상 버퍼 |
| `bloomExtract` | `R32G32B32A32_SFLOAT` | half-res | 밝은 영역 추출 결과 |
| `bloomBlurTemp` | `R32G32B32A32_SFLOAT` | half-res | 수평 블러 중간 결과 |
| `bloomBlur` | `R32G32B32A32_SFLOAT` | half-res | 최종 블러 결과 |

### 3.2 패스 선언

```cpp
// bloomExtract: hdrScene → bloomExtract (half-res)
graph.addPass(PassDesc{
    .name = "bloomExtract",
    .domain = PassDomain::Graphics,
    .reads = {{"hdrScene", ResourceUsage::Sampled}},
    .writes = {{"bloomExtract", ResourceUsage::ColorAttachment}},
    .callback = [this](...) { postProcessPass_.recordBloomExtract(...); },
});

// bloomBlurH: bloomExtract → bloomBlurTemp (수평)
graph.addPass(PassDesc{
    .name = "bloomBlurH",
    .domain = PassDomain::Graphics,
    .reads = {{"bloomExtract", ResourceUsage::Sampled}},
    .writes = {{"bloomBlurTemp", ResourceUsage::ColorAttachment}},
    .callback = [this](...) { postProcessPass_.recordBloomBlur(..., true); },
});

// bloomBlurV: bloomBlurTemp → bloomBlur (수직)
graph.addPass(PassDesc{
    .name = "bloomBlurV",
    .domain = PassDomain::Graphics,
    .reads = {{"bloomBlurTemp", ResourceUsage::Sampled}},
    .writes = {{"bloomBlur", ResourceUsage::ColorAttachment}},
    .callback = [this](...) { postProcessPass_.recordBloomBlur(..., false); },
});

// tonemap: hdrScene + bloomBlur → swapchain color
graph.addPass(PassDesc{
    .name = "tonemap",
    .domain = PassDomain::Graphics,
    .reads = {
        {"hdrScene", ResourceUsage::Sampled},
        {"bloomBlur", ResourceUsage::Sampled},
    },
    .writes = {{"color", ResourceUsage::ColorAttachment}}, // swapchain
    .callback = [this](...) { postProcessPass_.recordTonemap(...); },
});
```

### 3.3 의존성 순서

```
compute/IBL/shadow/sky/scene/grid
    ↓ (hdrScene 생산)
bloomExtract (hdrScene → bloomExtract)
    ↓
bloomBlurH (bloomExtract → bloomBlurTemp)
    ↓
bloomBlurV (bloomBlurTemp → bloomBlur)
    ↓
tonemap (hdrScene + bloomBlur → swapchain)
```

---

## 4. 파이프라인

### 4.1 파이프라인 종류

파이프라인은 세 종류이며, blur는 수평·수직이 **파이프라인 하나를 공유**하고 방향만 push constant로 구분합니다.

| 파이프라인 | 셰이더 | 비고 |
|------|--------|------|
| `extractPipeline_` | `postprocess.vert` + `bloom_extract.frag` | |
| `blurPipeline_` | `postprocess.vert` + `bloom_blur.frag` | 수평/수직 공유, 방향은 push constant |
| `tonemapPipeline_` | `postprocess.vert` + `tonemap.frag` | |

### 4.2 파이프라인 상태

| 속성 | 값 |
|------|-----|
| 래스터라이저 | 컬링 없음, front face CCW |
| 깊이 테스트 | 끔 (`depthEnabled = false`) |
| 깊이 쓰기 | 끔 |
| 블렌딩 | 끔 |
| Primitive Topology | Triangle List (full-screen triangle) |

### 4.3 Descriptor Sets

후처리 패스는 `FrameUniforms`를 쓰지 않고, 소스 텍스처를 **set 0**의 combined image sampler로 받습니다.

| 패스 | Set 0 binding 0 | Set 0 binding 1 |
|------|-------|-------|
| bloomExtract | `uSource` = `hdrScene` (Sampled) | — |
| bloomBlurH | `uSource` = `bloomExtract` (Sampled) | — |
| bloomBlurV | `uSource` = `bloomBlurTemp` (Sampled) | — |
| tonemap | `uHdrColor` = `hdrScene` (Sampled) | `uBloom` = `bloomBlur` (Sampled) |

레이아웃은 두 개입니다 — 샘플러 1개(`singleLayout_`, extract·blur)와 샘플러 2개(`dualLayout_`, tonemap). 프레임 슬롯(16)마다 descriptor set을 만들고, 매 프레임 이번 transient 뷰로 갱신한 뒤 draw 직전 bind합니다.

---

## 5. 셰이더 구현 상세

세 셰이더 모두 같은 push constant 블록 `Params { vec4 params; vec4 extent; }`를 쓰고, UV를 `gl_FragCoord.xy / extent.xy`로 계산합니다.

### 5.1 공통 Vertex Shader (`postprocess.vert`)

```glsl
// postprocess.vert
#version 450

// 5-D4: postprocess render pass용 fullscreen triangle이다.
void main() {
    vec2 positions[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(positions[gl_VertexIndex], 0.0, 1.0);
}
```

Full-screen triangle (3 vertices)로 화면 전체를 커버합니다. UV는 프래그먼트 셰이더가 `gl_FragCoord`에서 직접 계산하므로 정점 출력은 `gl_Position`뿐입니다.

### 5.2 Bloom Extract (`bloom_extract.frag`)

```glsl
layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(push_constant) uniform Params {
    vec4 params; // x=threshold, y=knee
    vec4 extent; // xy=출력 해상도
} pc;

void main() {
    const vec2 uv = gl_FragCoord.xy / max(pc.extent.xy, vec2(1.0));
    const vec3 color = texture(uSource, uv).rgb;
    const float brightness = max(color.r, max(color.g, color.b));
    const float threshold = pc.params.x;
    const float knee = max(pc.params.y, 1.0e-4);

    // threshold-knee 소프트 커브로 bright 영역 기여도 계산
    const float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    const float softContribution = (soft * soft) / (4.0 * knee);
    const float contribution = max(softContribution, brightness - threshold) / max(brightness, 1.0e-4);
    outColor = vec4(color * contribution, 1.0);
}
```

**입력**: `uSource` (set 0 binding 0, `sampler2D`) — `hdrScene`
**출력**: `bloomExtract` (half-res, `R32G32B32A32_SFLOAT`)

### 5.3 Bloom Blur (`bloom_blur.frag`)

```glsl
layout(set = 0, binding = 0) uniform sampler2D uSource;

layout(push_constant) uniform Params {
    vec4 params; // xy=blur direction: (1,0)=수평, (0,1)=수직
    vec4 extent; // xy=출력 해상도
} pc;

void main() {
    const vec2 uv = gl_FragCoord.xy / max(pc.extent.xy, vec2(1.0));
    const vec2 texel = 1.0 / max(pc.extent.xy, vec2(1.0));
    const vec2 offset = pc.params.xy * texel;

    // separable 9-tap 가우시안 (고정 가중치)
    vec3 sum = texture(uSource, uv).rgb * 0.2270270;
    sum += texture(uSource, uv + offset * 1.0).rgb * 0.1945946;
    sum += texture(uSource, uv - offset * 1.0).rgb * 0.1945946;
    sum += texture(uSource, uv + offset * 2.0).rgb * 0.1216216;
    sum += texture(uSource, uv - offset * 2.0).rgb * 0.1216216;
    sum += texture(uSource, uv + offset * 3.0).rgb * 0.0540540;
    sum += texture(uSource, uv - offset * 3.0).rgb * 0.0540540;
    sum += texture(uSource, uv + offset * 4.0).rgb * 0.0162162;
    sum += texture(uSource, uv - offset * 4.0).rgb * 0.0162162;
    outColor = vec4(sum, 1.0);
}
```

**입력**: `uSource` (set 0 binding 0) — 수평 패스는 `bloomExtract`, 수직 패스는 `bloomBlurTemp`
**출력**: `bloomBlurTemp` → `bloomBlur` (half-res, `R32G32B32A32_SFLOAT`)

### 5.4 Tonemap (`tonemap.frag`)

```glsl
layout(set = 0, binding = 0) uniform sampler2D uHdrColor;
layout(set = 0, binding = 1) uniform sampler2D uBloom;

layout(push_constant) uniform Params {
    vec4 params; // x=exposure, y=bloomStrength
    vec4 extent; // xy=출력 해상도
} pc;

vec3 acesTonemap(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
}

void main() {
    const vec2 uv = gl_FragCoord.xy / max(pc.extent.xy, vec2(1.0));
    const vec3 hdr = texture(uHdrColor, uv).rgb;
    const vec3 bloom = texture(uBloom, uv).rgb;
    const vec3 exposed = max((hdr + bloom * pc.params.y) * pc.params.x, vec3(0.0));
    outColor = vec4(clamp(acesTonemap(exposed), 0.0, 1.0), 1.0);
}
```

**입력**: `uHdrColor` (set 0 binding 0), `uBloom` (set 0 binding 1)
**출력**: swapchain 색 부착물 — sRGB 부착물의 하드웨어 변환으로 선형→sRGB 변환이 한 번만 일어난다

---

## 6. Push Constants 요약

세 패스가 같은 `Params` 블록을 쓰고 `params` 벡터에 서로 다른 값을 넣습니다.

| 패스 | `params.x` | `params.y` | `params.z/w` | `extent` |
|------|-----------|-----------|--------------|----------|
| bloomExtract | threshold | knee | 예약 | xy=출력 해상도 |
| bloomBlurH/V | 1 또는 0 (방향 x) | 0 또는 1 (방향 y) | 예약 | xy=출력 해상도 |
| tonemap | exposure | bloomStrength | 예약 | xy=출력 해상도 |

`--exposure` CLI 값이 tonemap의 `params.x`로 전달됩니다.

---

## 7. Transient 리소스 관리

### 7.1 메모리 사용량 (1280×720 기준)

| 리소스 | 형식 | 크기 | 메모리 |
|--------|------|------|--------|
| `hdrScene` | RGBA32F | 1280×720 | 14.75 MB |
| `bloomExtract` | RGBA32F | 640×360 | 3.69 MB |
| `bloomBlurTemp` | RGBA32F | 640×360 | 3.69 MB |
| `bloomBlur` | RGBA32F | 640×360 | 3.69 MB |
| **Total** | | | **~25.8 MB** |

`PostProcessPass::transientMemoryBytes(extent)`가 같은 추정치를 계산해 `postprocessBytes` 지표로 노출합니다 (5-D5).

### 7.2 TransientPool 관리

- `TransientPool`이 형식/크기/용도별로 캐싱
- 프레임 끝나면 `releaseAll()`로 반환 (파괴하지 않고 재사용)
- 300프레임 stress 테스트에서 메모리 증가 없음 검증됨

---

## 8. 옵션 및 제어

| 옵션 | 기본값 | 설명 |
|------|--------|------|
| `--postprocess on|off` | on | HDR bloom·tonemap 활성화 |
| `--exposure X` | 1.0 | tonemap 노출값 |
| `--async-compute on|off` | off | compute 큐로 gain 계산 분리 |

---

## 9. 핵심 코드

| 파일 | 역할 |
|------|------|
| `src/nxt/renderer/passes/postprocess/post_process_pass.hpp` | PostProcessPass 선언 |
| `src/nxt/renderer/passes/postprocess/post_process_pass.cpp` | PostProcessPass 구현 |
| `src/nxt/renderer/graph/renderer_graph.cpp` | transient 자원 생성과 4패스 선언 |
| `shaders/postprocess/postprocess.vert` | 공통 fullscreen triangle vertex shader |
| `shaders/postprocess/bloom_extract.frag` | bright 영역 추출 |
| `shaders/postprocess/bloom_blur.frag` | 가우시안 블러 (수평/수직 공유) |
| `shaders/postprocess/tonemap.frag` | ACES tonemap + bloom 합성 |

---

## 10. 검증

- **정확성**: 캡처 비교로 on/off 품질 차이 확인 (`maxDiff=138`, 99.997% 픽셀 차이)
- **성능**: `postprocessGpu` p50=0.135ms, transient 25.8 MB
- **메모리**: 300프레임 stress에서 transient 메모리 고정 확인
- **정합성**: swapchain sRGB 출력이 [0,1] 범위 내 clamp 확인

---

## 11. 한계 및 향후 개선

- **FXAA/TAA 미구현**: 안티앨리어싱 없음 (Phase 6 후보)
- **Bloom 품질**: separable 9-tap 가우시안, 품질/성능 트레이드오프
- **Tonemap**: ACES만 지원, 다른 tone curve 미지원
- **HDR 출력**: swapchain sRGB로 출력, HDR display 미지원