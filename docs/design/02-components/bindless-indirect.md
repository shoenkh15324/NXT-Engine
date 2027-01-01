# Bindless & Indirect Rendering 아키텍처 (Phase 5)

Phase 5에서 도입된 **바인드리스 디스크립터**, **간접 드로우**, **GPU 컬링**, **다중 간접 드로우**는 CPU 바인드 병목을 해소하고 GPU 주도 렌더링으로 전환하기 위한 기반 인프라입니다.

---

## 1. 설계 목표

| 목표 | 설명 |
|------|------|
| **CPU 드로우 콜 제거** | 오브젝트마다 `draw`/`drawIndexed` 호출 대신 GPU가 인수를 읽음 |
| **디스크립터 바인드 최소화** | 오브젝트마다 descriptor set 바인드 대신 인덱스로 텍스처/재질 접근 |
| **GPU 병렬 처리** | 컬링, 컴팩션, 간접 인수 생성을 GPU compute로 수행 |
| **확장성** | 10만+ 오브젝트에서도 CPU 오버헤드 선형 증가 방지 |

---

## 2. 전체 아키텍처

```mermaid
flowchart LR
    subgraph CPU["CPU (메인 스레드)"]
        Cull["Renderer::cull()\nDrawList 생성"]
        Prep["IndirectDrawPath::prepare()\nCPU 간접 인수 생성"]
        Writer["IndirectGpuWriter::prepare()\nGPU 컬링/다중간접 소스 준비"]
        Upload["InstanceUploader::upload()\n인스턴스 데이터 업로드"]
    end

    subgraph GPU["GPU"]
        ComputeCull["indirect_cull.comp\n프러스텀 컬링 + Compaction"]
        ComputeMulti["indirect_cull.comp\n다중 간접 구간 생성"]
        ScenePass["ScenePass::record()\ndrawIndirectCount / drawMultiIndirect"]
        PostProcess["PostProcessPass\nBloom + Tonemap"]
    end

    Cull --> Prep
    Prep --> ScenePass
    Writer --> ComputeCull
    ComputeCull --> ComputeMulti
    ComputeMulti --> ScenePass
    Upload --> ScenePass
```

---

## 3. 핵심 컴포넌트

### 3.1 Bindless Heap & Material Set (5-A)

#### BindlessHeap
- **역할**: descriptor 인덱스를 결정적으로 할당/해제하는 풀
- **계약**: LIFO 재사용, 동일 순서 → 동일 인덱스, 상한 초과 시 `HeapFull` 에러
- **타입**: `SampledImage`, `Sampler`, `UniformBuffer`, `StorageBuffer`, `StorageImage`

#### BindlessMaterialSet (5-A2)
- **구조**: set 1에 고정 크기 배열 2개
  - `binding 0`: `sampler2D baseColorTextures[64]` — 텍스처 인덱스
  - `binding 1`: `MaterialBuffer { MaterialData materials[64]; }` — 재질 스칼라 (metallic, roughness, useTexture)
- **레인 로컬**: 프레임 레인(16슬롯)마다 별도 UBO와 descriptor set
- **Fallback**: 슬롯 0은 1x1 흰색 텍스처, 재질 fallback

#### Per-texture Fallback (5-A4)
- `--bindless off` 시 per-texture descriptor set 경로 사용
- 텍스처당 descriptor set 1개 발급 (최대 256)
- push constant 96바이트로 color/metallic/roughness/space 전달

### 3.2 Indirect Drawing (5-B)

#### IndirectDrawPath (5-B2)
- **CPU 경로**: `context.drawList` 순회 → `DrawIndirect`/`DrawIndexedIndirect` 인수 생성
- **GPU 업로드**: 프레임 슬롯별 `BufferUsage::Indirect` 버퍼에 복사
- **제출**: 오브젝트마다 `drawCount = 1`로 `drawIndirect`/`drawIndexedIndirect`
- **기본값**: `--indirect off` (opt-in)

#### Indirect Buffer 계약 (5-B1)
- **슬롯**: 16개 (frameIndex % 16)
- **슬롯당 상한**: 131,072 draw 인수
- **스트라이드**: non-indexed 16B, indexed 20B
- **결정성**: 같은 frameIndex+인수열 → 같은 슬롯·오프셋·바이트

### 3.3 GPU Culling & Multi-Indirect (5-C4~C6)

#### IndirectGpuWriter
GPU 컬링·컴팩션·다중 간접 생성을 통합 관리:

| 기능 | 설명 |
|------|------|
| **단독 GPU Cull** (5-C4) | `IndirectCullSource` → 프러스텀 컬링 → 순서 보존 compaction → 소스별 간접 인수 |
| **다중 간접** (5-C5) | (pipeline kind, mesh, material set) 키로 안정 정렬 → 구간별 `drawIndirectCount` |
| **검증** (5-C6) | `--indirect-verify on` 시 CPU 경로와 GPU 결과 동기 비교 |

#### 3단계 Compaction (5-C5 GPU 컬링 부채 해소)

```mermaid
flowchart LR
    A[IndirectCullSource\n32,768 소스] --> B[Stage 1: Block Aggregate\n64-lane workgroup\n블록별 visible count]
    B --> C[Stage 2: Segment Prefix Scan\n구간별 prefix sum]
    C --> D[Stage 3: Output Compaction\nvisible만 압축 출력]
```

- **Workgroup**: 64 lanes (local_size_x = 64)
- **청크**: 32,768 소스 단위 분할
- **결과**: 소스별 간접 인수, 구간별 compacted 인수, draw별 `IndirectObjectRecord`, visible count

### 3.4 IndirectObjectRecord (5-C5)

다중 간접 구간에서 draw별로 셰이더가 읽는 레코드 (set 4 storage buffer):

```glsl
struct IndirectObjectRecord {
    mat4 transform;      // 모델 행렬
    vec4 baseColor;      // base color
    vec4 params;         // metallic, roughness, worldSpace, useTexture
    uvec4 indices;       // x=textureIndex, y=materialIndex, z=visibleOrdinal, w=segmentIndex
};
```

**셰이더 접근** (`scene_indirect.vert`, `scene_pertexture_indirect.vert`):
```glsl
uint drawIndex = gl_DrawIDARB;  // SPIR-V DrawIndex
IndirectObjectRecord record = objectRecords[drawIndex + recordBase];
```

---

## 4. 파이프라인 및 셰이더

### 4.1 ScenePass 드로우 경로 우선순위

1. **다중 간접** (`resources.multiIndirectReady`) — `recordMultiIndirect`
2. **GPU 컬링** (`resources.gpuCullReady`) — `recordGpuCull`
3. **간접** (`context.indirect && resources.indirectReady`) — `recordPerObject(indirect=true)`
4. **다중 드로우** (`context.multiDraw`) — `recordMultiDraw` (5-A3)
5. **인스턴스** (`batchList` + upload valid) — `recordInstanced`
6. **일반** — `recordPerObject(indirect=false)` 폴백

### 4.2 셰이더 변형

| 경로 | Bindless On | Bindless Off |
|------|-------------|--------------|
| 일반/간접 | `scene.vert` + `scene.frag` | `scene_pertexture.vert` + `scene_pertexture.frag` |
| 인스턴스 | `scene_instanced.vert` + `scene.frag` | `scene_pertexture_instanced.vert` + `scene_pertexture.frag` |
| 다중 드로우 | `scene.vert` + `scene.frag` | `scene_pertexture.vert` + `scene_pertexture.frag` |
| 다중 간접 | `scene_indirect.vert` + `scene_indirect.frag` | `scene_pertexture_indirect.vert` + `scene_pertexture_indirect.frag` |
| GPU 컬링 | `scene_indirect.vert` + `scene_indirect.frag` | (미지원) |

### 4.3 Push Constants

| 모드 | 크기 | 구성 |
|------|------|------|
| Bindless On | 80 bytes | `mat4 transform` (64B) + `uvec4 indices` (16B: texIdx, matIdx, space, 0) |
| Bindless Off | 96 bytes | `mat4 transform` (64B) + `vec4 color` (16B) + `vec4 params` (16B: useTex, metallic, roughness, space) |
| 인스턴스 | 80 bytes | location 3~6: transform columns, location 7: color |

---

## 5. Descriptor Set 구성 (ScenePass)

| Set | Binding | Bindless On | Bindless Off |
|-----|---------|-------------|--------------|
| 0 | 0 | `FrameUniforms` (256B) | 동일 |
| 1 | 0 | `sampler2D baseColorTextures[64]` | `sampler2D baseColorTexture` (단일) |
| 1 | 1 | `MaterialBuffer { materials[64] }` | 없음 |
| 2 | 0,1 | ShadowParams + ShadowMap | 동일 |
| 3 | 0 | PostProcess Gain (5-C3) | 동일 |
| 4 | 0 | IndirectObjectRecord (5-C5) | (미사용) |
| 5 | 0,1,2 | IBL: irradiance/prefiltered/BRDF | 동일 |

- Set 0,1: 프레임 레인별 16슬롯, 생성 시 1회 bind, 프레임마다 내용만 `memcpy`
- Set 1 텍스처 배열: 생성 시 fallback으로 채움, 업로드/해제 시 슬롯 갱신
- Set 4: 다중 간접 경로에서만 bind

---

## 6. 성능 및 메모리

### 6.1 100k 오브젝트 벤치마크 (Phase 5-C6)

| 경로 | Draws | CPU Record p50 | GPU Frame p50 | Slots Memory |
|------|-------|----------------|---------------|--------------|
| Per-object | 65,025 | 23.85 ms | 0.89 ms | 0 |
| CPU Multi-indirect | 2 | 9.18 ms | 1.44 ms | 182 MiB |
| GPU Cull + Multi | 4 | 12.68 ms | 1.51 ms | 182 MiB |

### 6.2 메모리 사용량

| 리소스 | 크기 |
|--------|------|
| Bindless Heap | 33 KB (allocations=2, peak=5) |
| Material Set (per lane) | 64 × (MaterialData 32B) = 2 KB |
| GPU Cull/Multi Slots | 36 버퍼 × 5.3 MiB = **182 MiB** |
| IBL Resources | 6.09 MiB |
| Post-process Transient | 24.6 MiB |

### 6.3 기본값 정책

모든 GPU-driven 경로는 **opt-in (기본 off)**:
- 182 MiB 슬롯 메모리 부담
- 저부하 시 오버헤드
- dzn 등 비conformant 드라이버에서 폴백 필요

---

## 7. 디버깅 및 검증

### 7.1 검증 모드

| 옵션 | 기능 |
|------|------|
| `--indirect-verify on` | GPU 결과 CPU 경로와 동기 비교 (`mismatchBytes=0` 검증) |
| `--feature-report` | `DeviceFeatures` JSON 출력 (bindless/indirect/GPU cull 지원 여부) |
| `--report-json` | 벤치마크 JSON에 `indirectDraws`, `indirectBuffers` 등 포함 |

### 7.2 캡처 비교

```bash
# GPU cull vs CPU 경로 픽셀 정확도 비교
tools/compare_frames.py gpu_cull.ppm cpu_path.ppm
# maxDiff=0, diffPixels=0/921600 (정확도 검증 통과)
```

---

## 8. 핵심 코드 위치

| 영역 | 파일 |
|------|------|
| **Bindless Heap** | `src/nxt/renderer/descriptor/bindless_heap.*` |
| **Material Set** | `src/nxt/renderer/descriptor/material_set.*` |
| **Indirect Buffer** | `src/nxt/renderer/indirect/indirect_buffer.*` |
| **Indirect Path** | `src/nxt/renderer/indirect/indirect_path.*` |
| **GPU Writer** | `src/nxt/renderer/indirect/indirect_gpu_writer.*` / `prepare.cpp` / `verify.cpp` |
| **ScenePass 기록** | `src/nxt/renderer/passes/scene/scene_pass_record.cpp` |
| **Compute 셰이더** | `shaders/compute/indirect_cull.comp` / `indirect_compact.comp` |
| **씬 셰이더** | `shaders/scene/scene_indirect.*`, `scene_pertexture_indirect.*` |

---

## 9. 한계 및 향후 과제

- **Shadow Pass**: 아직 per-object draw (인스턴싱/간접 미지원)
- **Transparency/OIT**: 미지원
- **Meshlet/Nanite**: 미구현 (Phase 6 후보)
- **Ray Tracing**: 미구현
- **Device Lost Recovery**: Fail-fast 유지, 복구 미구현

---

## 10. 관련 문서

| 문서 | 설명 |
|---|---|
| [renderer.md](renderer.md) | Renderer 전체 설계 — bindless/indirect 경로가 ScenePass에 어떻게 통합되는지 |
| [rhi.md](rhi.md) | RHI 추상화 — `QueueRole`, compute/transfer 큐, descriptor indexing 기능 탐지 |
| [assets.md](assets.md) | 에셋 파이프라인 — IBL probe 데이터와 bindless 텍스처 업로드 연계 |
| [../03-pipeline/passes/scene-pass.md](../03-pipeline/passes/scene-pass.md) | ScenePass 상세 — bindless/indirect/multi-indirect/GPU cull 드로우 경로 우선순위 |
| [../03-pipeline/passes/compute-pass.md](../03-pipeline/passes/compute-pass.md) | ComputePass — 후처리 gain compute 패스 (5-C3) |
| [../03-pipeline/async-asset-loading.md](../03-pipeline/async-asset-loading.md) | 비동기 업로드 — transfer/compute 큐로 bindless descriptor·간접 버퍼 업로드 |
| [../03-pipeline/render-graph.md](../03-pipeline/render-graph.md) | 렌더 그래프 — compute 패스 배리어, transient 풀, bindless 힙 수명 관리 |
| [../../roadmap/phase5.md](../../roadmap/phase5.md) | Phase 5 로드맵 — 5-A~5-D 단계별 목표·게이트·측정 결과 |
| [../../benchmarks/phase5/phase5-c6.md](../../benchmarks/phase5/phase5-c6.md) | 5-C6 측정 리포트 — GPU 컬링·다중 간접·비동기 컴퓨트 비용 상세 |