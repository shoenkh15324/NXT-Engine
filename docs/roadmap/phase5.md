# Phase 5 — GPU 구동 렌더링과 고급 기법

> **목표**: 다중 패스·재질·그림자를 갖춘 경로를 **GPU 구동 경로**로 바꾸고, 바인드리스·간접 드로우·비동기 컴퓨트·환경 광원·후처리를 얹어 고급 렌더링 경로의 정확성과 비용을 측정한다.
> 최종 산출물은 "완전한 AAA 렌더러"가 아니라 **GPU 구동 제출의 정확성, 바인드리스 한계, 비동기 업로드/컴퓨트의 동기화, IBL 품질·비용, 후처리 기준선**이다.

**상태**: 완료. 5-A~5-D의 GPU 구동 렌더링·바인드리스·간접·비동기 업로드/컴퓨트·IBL·후처리와 유지보수 게이트(5-D6)까지 끝났다.
이 문서의 항목은 완료된 기능의 계약과 측정 기준선이다.

---

## 1. 마일스톤과 게이트

| 마일스톤 | 답하려는 질문 | 산출물 |
|---|---|---|
| **5-A 바인드리스·다중 드로우** | 수천 재질·텍스처를 바인드 교체 없이 그릴 수 있나? | bindless descriptor 힙, 다중 드로우, 재질·텍스처 배열 |
| **5-B 간접·GPU 구동 렌더링** | CPU가 draw 하나를 내보내는 병목을 줄일 수 있나? | indirect draw, GPU 드로우 인수 생성, DrawIndirect |
| **5-C 비동기 컴퓨트·전용 큐·GPU 구동 제출** | 업로드·컴퓨트가 그래픽스 프레임을 막지 않고 CPU draw 제출을 GPU로 옮길 수 있나? | transfer/compute 큐, 비동기 업로드, GPU 컬링, 다중 간접 드로우, 비동기 간접 인수 |
| **5-D IBL·환경 맵·후처리** | 환경 광원과 화면 후처리를 재현 가능한 비용으로 넣을 수 있나? | irradiance map, pre-filtered map, BRDF LUT, bloom/tonemap |

```text
Phase 4 인계 → 5-A → [게이트 A] → 5-B → [게이트 B] → 5-C → [게이트 C] → 5-D
             바인드리스       간접·GPU 구동      비동기 컴퓨트      IBL·후처리
```

정확성·수명 게이트를 통과하지 못하면 다음 단계로 넘어가지 않는다.
성능 미달은 측정 구간과 원인을 기록하고, 해당 단계의 범위를 줄여 다시 검증한다.

### 착수 게이트 — Phase 4 인계

- Phase 4의 패스 그래프·재질·그림자·인스턴싱 계약이 닫혀 있어야 한다.
- Phase 4 기준선(per-object vs instanced, 그림자 해상도·bias)을 같은 빌드·환경에서 다시 잴 수 있어야 한다.
- `src/nxt/renderer/graph/render_graph.hpp`, `material/material.hpp`, `passes/render_pass.hpp`가 Phase 4에서 계약대로 구현되어 있어야 한다.
- Phase 5는 Phase 4의 transient 자원·배리어·descriptor 수명을 전제로 하므로, Phase 4가 끝나지 않았다면 5-A만 먼저 만들지 않는다.
- 5-A0의 기능 탐지·폴백 계약이 먼저다.
  bindless·간접·전용 큐를 지원하지 않는 환경에서도 기존 경로로 실행·측정할 수 있어야 한다.

---

## 2. 공통 원칙

| 원칙 | 계약 |
|---|---|
| **GPU 구동은 마지막 최적화** | CPU 드로우 비용을 잰 뒤에만 간접·GPU 구동을 넣는다. 측정 전 도입하지 않는다 |
| **바인드리스는 descriptor 수명 뒤에** | bindless는 descriptor 힙/풀 수명과 인바운드 동기화가 맞은 뒤에만 도입한다 |
| **비동기는 동기화 계약과 함께** | 전용 큐·비동기 컴퓨트는 읽기·쓰기 의존성과 배리어 규칙을 먼저 정한다 |
| **환경 광원은 데이터로** | IBL 큐브맵·BRDF LUT는 assets가 소유하고, renderer가 샘플러·descriptor를 소유한다 |
| **후처리는 패스로** | bloom·tonemap·FXAA·TAA는 패스 그래프의 패스로 추가한다. 화면 통과(present) 순서를 바꾸지 않는다 |
| **측정 후 최적화** | meshlet·nanite 스타일 culling·ray tracing은 비용을 잰 뒤에만 후보로 올린다 |
| **정확성 먼저** | GPU 구동·bindless·비동기는 검증 레이어 ON에서 먼저 닫는다. 성능 판정은 검증 OFF에서 한다 |
| **기존 경로 유지** | 10만 삼각형·Phase 2~4 경로를 같은 빌드에서 전환·비교할 수 있게 둔다 |

### 계층과 데이터 흐름

```text
content/                        런타임 콘텐츠
   ↓ platform 파일 읽기
assets                          CPU 메시·텍스처·환경 맵·BRDF LUT
   ↓ 핸들
engine/scene                    논리 씬·조명·환경 설정
   ↓ SceneProxy
renderer/world                  GPU Mesh·Texture·Material·Indirect Buffer
   ↓
renderer/graph                  패스 선언·의존성·transient·bindless 힙
   ↓
renderer/passes                 shadow · main · ibl · bloom · tonemap · present copy
   ↓
graphics/backends/vulkan        bindless descriptor · indirect · transfer/compute 큐
   ↓
화면
```

`renderer`는 `vk::`를 모르고, 그래프는 특정 백엔드를 모른다.
`engine`은 graphics 핸들을 보관하지 않는다.

### GPU 구동과 비동기

- bindless는 descriptor set을 오브젝트마다 binding하지 않고, 셰이더에서 descriptor index로 직접 참조한다.
  Phase 5에서는 텍스처 배열·재질 배열을 bindless 힙에 올린다.
- 간접 드로우는 CPU가 draw 인수를 직접 기록하지 않고, GPU가 작성한 indirect buffer에서 읽는다.
  뷰 프러스텀 컬링을 GPU에서 수행하는 경로도 후보지만, Phase 5에서는 CPU culling 결과를 indirect 버퍼에 쓰는 수준부터 시작한다.
- 비동기 컴퓨트는 업로드·데노이즈·후처리 일부를 그래픽스 큐와 분리된 compute 큐에서 수행한다.
  그래픽스와 compute 간의 배리어·세마포어 동기화를 명시한다.
- 전용 transfer queue는 staging 업로드를 그래픽스 제출과 분리한다.
  첫 구현은 graphics queue를 재사용하고, 업로드 병목이 측정되면 transfer queue를 추가한다.

---

## 3. 지표와 판정

| 지표 | 정의 |
|---|---|
| `descriptor binds` | 프레임에 바인드한 descriptor set 수. bindless 전환 전/후 비교 |
| `bindless accesses` | 셰이더가 bindless 힙에서 참조한 descriptor 수 (인스트루먼테이션 지원 시) |
| `draw calls` | 제출한 draw 수 (visible / total) |
| `indirect draws` | 간접 버퍼에서 읽어 그린 draw 수 |
| `batches / instances per draw` | 배치당 평균 인스턴스 수 |
| `cpu record` | 명령 기록 CPU 시간 (간접 버퍼 기록 포함 여부 구분) |
| `cpu submit` | 제출 호출 CPU 시간 |
| `gpu frame` | timestamp start → end |
| `gpu pass` | 패스별 GPU 시간 (shadow · main · ibl · bloom · tonemap) |
| `upload CPU / GPU` | 비동기 업로드 구간의 CPU/GPU 비용 |
| `compute ms` | 비동기 컴퓨트 패스의 GPU 시간 |
| `queue wait` | 그래픽스·compute·transfer 큐 간 동기화 대기 시간 |
| `ibl gpu` | irradiance/pre-filter/BRDF 패스 GPU 시간 |
| `postprocess gpu` | bloom·tonemap·FXAA·TAA 패스 GPU 시간 합계 |
| `memory` | bindless 힙·간접 버퍼·환경 맵·후처리 버퍼별 현재/최대 바이트 |

- 프레임 지표는 워밍업 60프레임을 제외하고 중앙값·p95로 기록한다.
- bindless 전환 비교는 **같은 visible 집합, 같은 카메라, 같은 콘텐츠 해시**에서 한다.
- GPU 구동 비교는 CPU culling → indirect 기록 경로와 per-object 경로를 같은 조건에서 잰다.
- 비동기 큐는 그래픽스 프레임을 막지 않아야 하며, `queue wait`와 프레임 p95를 함께 기록한다.
- IBL·후처리는 on/off와 해상도를 바꿔 비교하고, 화면 출력 품질 차이를 리포트한다.
- 성능 판정은 Release/RelWithDebInfo에서 한다.
  Debug + 검증 레이어는 정확성 검증에 쓴다.
- 해상도, present 방식, 환경 맵 해상도, 후처리 설정, 큐 구성, CPU/GPU/드라이버/컴파일러를 결과와 함께 기록한다.

---

## 4. 5-A — 바인드리스와 다중 드로우

**목표**: 수천 개의 재질·텍스처를 descriptor set 교체 없이 바인드리스 힙으로 참고하고, 다중 드로우/간접 버퍼로 draw 호출 overhead를 줄인다.

**제약**

- 첫 구현은 **텍스처 배열 + 재질 배열을 bindless 힙에 올리는 수준**이다.
  전체 자원을 bindless로 옮기는 것은 측정 후 결정한다.
- 배열 packing은 업로드가 끝난 `TextureHandle`을 대상으로 한다.
  파일 읽기·디코딩을 메인 스레드로 되돌리지 않고, 2-B의 비동기 완료 경로를 유지한다.
- bindless 힙은 프레임 간 재사용하고, in-flight 프레임에서 쓰는 힙 영역을 덮어쓰지 않는다.
- descriptor 인덱스는 재질·텍스처 핸들과 1:1로 매핑한다.
  핸들 해제 시 인덱스를 재사용할지 영구히 비울지 정책을 정한다.
- 다중 드로우는 `drawMulti` 또는 개별 draw를 묶는 경로다.
  간접 버퍼는 4-B에서 별도로 다룬다.
- 기존 per-object descriptor binding 경로를 유지하고, `--bindless on|off`로 같은 빌드에서 비교한다.

**순서**: 5-A0 → 5-A1 → 5-A2 → 5-A3 → 5-A4

### 5-A0 — 기능 탐지와 폴백 계약 (완료)

- **목표:** bindless·간접 드로우·전용 큐 같은 선택 기능을 장치가 지원하는지 시작 시 판정하고, 미지원 환경에서도 같은 빌드가 기존 경로로 동작하게 한다.
- **작업 내용:** instance/device 기능 비트와 한계(`maxPerStageDescriptor*`, `descriptorIndexing`, `drawIndirect`, timestamp, 큐 패밀리·전용 transfer/compute 큐)를 조회하는 `DeviceFeatures`를 만든다.
  지원 표와 미지원 시 폴백 경로를 정하고, 시작 로그·벤치마크 리포트에 판정 결과를 남긴다.
  WSLg/dzn처럼 제약이 큰 환경의 지원 범위를 문서로 고정한다.
  `--feature-report` 또는 동등한 출력으로 같은 정보를 기계 판독 가능하게 남긴다.
- **완료 조건:** 지원/미지원 환경 모두에서 실행되고, 미지원 기능은 명시적 폴백으로 내려가며, 기능 판정이 로그·리포트·문서에서 같은 값을 가리킨다.

### 5-A1 — 바인드리스 계약 (완료)

- **목표:** bindless 힙의 생명주기와 인덱스 할당 규칙을 고정한다.
- **작업 내용:** `BindlessHeap`(또는 동등한 추상화)을 두고, 텍스처·재질 descriptor를 힙 슬롯에 할당한다.
  힙 풀·인덱스 재사용 정책·상한을 정한다.
  `MAX_BINDLESS_DESCRIPTORS` 같은 상한을 두고 초과 시 오류로 거부한다.
- **완료 조건:** 힙 할당·해제가 결정적이고, 같은 순서로 할당하면 같은 인덱스를 받으며, 상한 초과가 명시적 오류다.

### 5-A2 — 재질·텍스처 배열 (완료)

- **목표:** 재질별 개별 descriptor set을 배열 텍스처·배열 버퍼로 통합한다.
- **작업 내용:** base color 텍스처를 2D 배열로 packing하고, 재질 스칼라(metallic·roughness·base color factor)를 uniform/SSBO 배열로 올린다.
  노멀 없는 메시·텍스처 누락은 대체 값으로 처리한다.
- **완료 조건:** 서로 다른 재질·텍스처가 bindless 인덱스로 올바르게 샘플링되고, 텍스처 누락은 대체 색으로 끝나며, 검증 오류가 0이다.

### 5-A3 — 다중 드로우 경로 (완료)

- **목표:** draw 호출을 묶어 CPU 제출 비용을 줄인다.
- **작업 내용:** `Renderer`에 다중 드로우 경로를 추가하고, 컬링 결과에서 draw 인수 배열을 만든다.
  기존 per-object draw 경로와 출력이 같게 유지한다.
  draw 수·버텍스 수·인스턴스 수를 센다.
- **완료 조건:** draw 수 감소와 `cpu submit` 감소가 측정되고, per-object 경로와 출력이 허용 오차 안에서 일치한다.
- **검증 결과:** `--scene objects --objects 12 --instancing off`에서 `--multidraw on`은 `draws` 12→1,
  `subDraws=12`, `vertices=36`, `instances=12`로 같았고, indexed 경로(`--scene shadow-fixture --shadow on`)는
  `draws` 4→2, `subDraws=4`, `vertices=114`, `instances=4`로 같았다. 두 씬 모두 프레임 캡처 비교가
  `maxDiff=0`(921600픽셀 중 차이 0)이고 검증 ERROR 0건이다.
  다만 `CommandEncoder::drawMulti` 기본 구현은 번들 안 명령마다 push constant와 개별 draw를 기록하므로
  300프레임 측정에서 `cpu record` p50은 1.754→1.737ms, `cpu submit` p50은 0.084→0.083ms로
  유의미한 감소가 없었다. 이 제출 비용과 인수 배열 비용은 Gate A 판정에 남긴다.

### 5-A4 — 바인드리스 측정 (완료)

- **목표:** bindless on/off와 재질 수를 바꿔 비용을 분리한다.
- **작업 내용:** 재질 1개·8개·64개, bindless on/off를 같은 카메라·콘텐츠에서 비교한다.
  `descriptor binds`, `cpu record`, `cpu submit`, `gpu frame`, `memory`를 기록한다.
- **완료 조건:** 재질 수에 따른 비용 표가 있고, bindless가 `descriptor binds`를 줄이며, 프레임 중 힙 재할당이 0이다.
- **측정 결과:** [phase5-a4.md](../benchmarks/phase5/phase5-a4.md) — 재질 1/8/64 × bindless on/off 비용 표와 검증 결과를 기록했다.

**게이트 A — 간접 드로우를 넣을 것인가**

- bindless 계약·재질 배열·다중 드로우가 검증되고, 검증 오류 0, 힙 상한·재사용 정책이 문서에 → 5-B로 진행한다.
- `cpu submit`이 줄지 않거나 오히려 느려진다 → draw 묶음 크기·인수 배열 비용을 먼저 측정한다.
- 힙 인덱스 충돌·descriptor 오버런 → 5-A1·5-A2를 먼저 고친다.
- bindless가 프레임 예산을 잡아먹는다 → 힙 캐시·정적 할당을 검토한다.

---

## 5. 5-B — 간접·GPU 구동 렌더링

**목표**: CPU가 draw 인수를 직접 내보내는 경로를 간접 버퍼로 바꾸고, GPU가 draw 인수를 작성·소비하는 경로의 정확성과 비용을 측정한다.

**제약**

- 첫 구현은 **CPU culling → indirect buffer 작성 → 간접 드로우** 경로다.
  GPU 측 culling(visible 계산)은 후보로 남긴다.
- 간접 버퍼는 프레임 슬롯·인스턴스 수·인덱스 범위를 가진다.
  in-flight 프레임에서 쓰는 버퍼 영역을 덮어쓰지 않는다.
- draw 인수는 정점 수·인스턴스 수·첫 정점·첫 인스턴스를 포함한다.
  인덱스 드로우 경로는 인덱스 버퍼 오프셋도 추가한다.
- 기존 per-object 경로를 유지하고, `--indirect on|off`로 같은 빌드에서 비교한다.
- 간접 드로우 버퍼 생성·매핑·언매핑 비용을 `cpu record`와 분리해 잔다.

**순서**: 5-B1 → 5-B2 → 5-B3 → 5-B4

### 5-B1 — 간접 버퍼 계약 (완료)

- **목표:** 간접 버퍼의 생명주기와 draw 인수 형식을 고정한다.
- **작업 내용:** `IndirectBuffer`(또는 동등한 추상화)를 두고, draw 인수 배열을 관리한다.
  프레임 슬롯 수·최대 draw 수·인덱스 드로우 지원을 정한다.
- **완료 조건:** 간접 버퍼 할당·기록·제출이 결정적이고, 상한 초과가 명시적 오류다.

### 5-B2 — CPU culling → 간접 기록 (완료)

- **목표:** 컬링 결과를 간접 버퍼에 쓰고, 간접 드로우로 그린다.
- **작업 내용:** `Renderer`가 컬링 결과에서 간접 draw 인수를 생성하고 버퍼에 기록한다.
  `DrawIndirect` 파이프라인 경로를 추가한다.
  draw 순서는 월드 순서를 유지한다.
- **구현:** `IndirectBufferUploader`(`indirect_buffer.*`)가 모드별 `BufferUsage::Indirect` 연속
  버퍼에 프레임 슬롯 바이트를 업로드하고, `IndirectDrawPath`(`indirect_path.*`)가 CPU
  인수 생성·업로드·제출 뷰·통계를 묶는다. RHI `drawIndirect`/`drawIndexedIndirect`와
  Vulkan 번역을 추가했다. `ScenePass`는 우선순위에 따라 간접 → 다중 드로우 → 인스턴스 →
  일반 경로로 기록하고, `--indirect on|off` 기본값은 `off`다. 오브젝트별 push constant
  차이 때문에 간접 draw는 `drawCount = 1`로 제출한다.
- **완료 조건:** 간접 드로우의 visible 집합이 per-object 경로와 같고, draw 수가 일치하며, 검증 오류가 0이다.
- **비교·기본값:** per-object 대비 비용 비교와 최종 기본값 확정은 5-B4에서 측정한다.

### 5-B3 — GPU draw 인수 작성 (완료)

- **목표:** GPU가 CPU가 선별한 visible 목록에서 draw 인수를 직접 작성하는 경로를 검증한다.
  (GPU culling 자체는 후보로 남긴다.)
- **작업 내용:** `IndirectGpuWriter`(`indirect_gpu_writer.*`)가 프레임 슬롯별
  `IndirectSource`(visible·kind·count·first·vertexOffset)를 준비하고,
  `shaders/compute/indirect_compact.comp` compute 셰이더가 이를 비인덱스·인덱스 draw 인수로
  순서 보존 compaction한다. RHI에 compute shader/pipeline, storage buffer descriptor와
  갱신, compute dispatch, `CommandEncoder` compute API를 추가하고 Vulkan compute pipeline·
  storage buffer·`ComputeShader -> DrawIndirect` 배리어를 구현했다. 셰이더는 sandbox 로딩과
  `EngineDesc`/`RendererDesc`를 통해 전달하며, `--indirect on`에서 CPU 경로 뒤에 실행한다.
- **구현:** 5-B3는 측정용이므로 compute를 전용 command buffer에 동기 제출하고 fence로
  완료를 기다린 뒤, host-visible 결과를 CPU `IndirectPath` 인수와 바이트 비교한다. 불일치하면
  `mismatchBytes`를 기록하고 CPU 간접 경로로 폴백하며, 일치할 때만 `ScenePass`가 GPU 작성
  뷰를 사용한다. compute→drawIndirect 가시성은 `recordBarrier()`로 보장한다.
- **완료 조건:** GPU 작성 경로가 CPU 작성 경로와 같은 visible 집합과 인수 바이트를 내며,
  검증 오류가 0이다.
- **검증:** 기본 demo(인덱스)와 `--scene objects`(비인덱스) 실행에서 `mismatchBytes=0`,
  `status=ok`, 검증 오류 0을 확인했다.
- **후속:** 비동기 compute 제출·전용 compute queue·semaphore 동기화와 GPU 컬링·다중 간접 드로우는
  5-C1·5-C4·5-C5에서 확장한다. per-object 대비 비용 측정과 기본값 확정은 5-B4에서 다룬다.

### 5-B4 — 간접 드로우 측정 (완료)

- **목표:** per-object와 간접 드로우를 같은 조건으로 비교한다.
- **작업 내용:** `--indirect on|off`, draw 수 스윕을 잰다.
  `indirect draws`, `cpu record`, `cpu submit`, `gpu frame`, `instances / draw`를 기록한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 간접 드로우가 `cpu submit`을 줄이며, 출력 차이가 허용 오차 안이다.
- **측정 결과:** [phase5-b4.md](../benchmarks/phase5/phase5-b4.md) — 비인덱스 12~676 draw·인덱스 12~996 draw 스윕에서
  간접 드로우는 per-object와 draw 수가 같고, `cpu submit` p50은 인덱스 4쌍 모두와 비인덱스 3쌍에서
  0.001~0.020ms 감소했지만 비인덱스 12 draw에서는 0.127→0.140ms로 증가했다. 5-B3 동기 compute
  검증 비용 때문에 `cpu record`는 모든 on 조합에서 0.5~2.6ms 증가했다. 8쌍 스윕 캡처와 demo 캡처는
  모두 `maxDiff=0`, diffPixels 0/921600이고 검증 오류 0건이다.
- **기본값:** `RenderFeatures::indirect = false` 유지(`--indirect on`은 opt-in). `cpu record` 증가와
  작은 `cpu submit` 이득 때문에 기본 on으로 전환하지 않는다.
- **게이트 B 판정:** 출력·계약 검증은 통과했으나 `cpu submit` 이득이 미미하고 `cpu record`가 증가하므로
  "간접 드로우 이득이 미미하다 → 5-C에서 GPU 구동 제출을 보완한 뒤 재측정한다" 분기를 적용한다.
  동기 compute 제출·fence 대기는 5-C4의 비동기 간접 인수·GPU 컬링에서 제거하고,
  다중 간접 드로우를 5-C5에서 추가한 뒤 5-C6에서 고 draw 수까지 재측정한다.

**게이트 B — 비동기 컴퓨트를 넣을 것인가**

- 간접 드로우 계약·측정이 검증되고, 검증 오류 0, `cpu submit` 감소가 측정되면 → 5-C로 진행한다.
- 간접 버퍼 기록이 프레임을 지배한다 → 버퍼 재사용·매핑 전략을 먼저 고친다.
- GPU 작성 경로가 visible 집합을 다르게 만든다 → 5-B3를 먼저 고친다.
- 간접 드로우 이득이 미미하다 → 5-C4~C6에서 비동기 간접 인수·GPU 컬링·다중 간접 드로우를 완성한 뒤 재측정한다.

---

## 6. 5-C — 비동기 컴퓨트·전용 큐와 GPU 구동 제출

**목표**: 업로드·컴퓨트 작업을 그래픽스 큐와 분리된 compute/transfer 큐에서 수행하고,
프러스텀 컬링·간접 인수 작성·다중 간접 드로우 제출을 GPU로 옮겨 CPU 제출 비용을 줄인다.

**제약**

- 첫 구현은 **그래픽스 큐 + 전용 transfer/compute 큐** 두 개다.
  async compute의 범위는 업로드·데노이즈·후처리 일부와 GPU 컬링·간접 인수 작성이다.
- 큐 간 배리어·세마포어 동기화를 명시하고, 그래픽스 제출이 compute 완료를 기다리는 지점을 문서화한다.
- 전용 transfer queue는 staging 업로드를 그래픽스 제출과 분리한다.
  첫 구현은 graphics queue를 재사용하고, 업로드 병목이 측정되면 transfer queue를 추가한다.
- GPU 컬링·간접 인수 작성은 프레임 슬롯을 이중화해 **프레임 N+1 인수를 프레임 N 그래픽스와 겹쳐**
  compute 큐에서 만들고, 프레임 N+1 그래픽스 제출이 세마포어로 완료를 기다리게 한다.
  CPU는 compute fence를 기다리지 않는다.
- 5-B3의 CPU 검증용 동기 submit·fence 대기·매 프레임 readback 바이트 비교는 측정 경로에서 제거한다.
  CPU와의 정확성 비교는 `--indirect-verify on|off`(기본 off)로 분리해 테스트·검증 실행에서만 수행한다.
- 오브젝트별 push constant를 프레임 슬롯 storage buffer/인스턴스 데이터로 옮겨
  `drawIndirect`/`drawIndexedIndirect`의 `drawCount > 1` 다중 간접 드로우로 제출할 수 있게 한다.
  배치는 (pipeline kind, material set) 키로 안정 정렬하며 같은 키 안에서는 월드 순서를 유지한다.
- GPU culling 결과는 CPU culling과 같은 visible 집합·draw 순서(배치 내부)를 내야 한다.
  `drawIndirectCount`/`drawIndexedIndirectCount` 미지원 환경은 기능 탐지로 5-B3 CPU 작성 경로에 폴백한다.
- `--async-compute on|off`, `--transfer-queue on|off`, `--gpu-cull on|off`,
  `--multi-indirect on|off`, `--indirect-verify on|off`로 같은 빌드에서 비교한다.

**순서**: 5-C1 → 5-C2 → 5-C3 → 5-C4 → 5-C5 → 5-C6

### 5-C1 — 큐 계약 (완료)

- **목표:** 그래픽스·compute·transfer 큐의 역할과 동기화 지점을 고정한다.
- **작업 내용:** RHI에 큐 생성·제출·대기 API를 추가한다.
  큐 패밀리·큐 인덱스·세마포어·펜스 연동을 정한다.
  장치 기능 탐지(`asyncCompute`, `transferQueue`)와 단일 큐 폴백, `queue wait` 계측을 함께 넣는다.
- **구현:** RHI `Device`에 `QueueRole`·`QueueInfo`, `queue()`·`computeQueue()`·`transferQueue()`·
  `queueInfo()`·`waitQueueIdle()`을 추가하고, `SubmitDesc::queueRole`과 4인자 fence 제출 오버로드로
  제출 대상 큐를 고른다. Vulkan `VulkanDevice`는 그래픽스 외 전용 compute/transfer family가 있으면
  큐를 만들고 없으면 그래픽스 큐로 폴백한다. 제출 대기 단계도 역할별로 compute는 `ComputeShader`,
  transfer는 `Transfer`, 그래픽스는 `ColorAttachmentOutput | Transfer`를 쓴다. `RenderFeatures`에
  `asyncCompute`·`transferQueue`(기본 off)를 추가하고 Engine은 미지원 요청을 경고 후 단일 큐로
  폴백한다. `queue wait`는 현재 swapchain acquire 대기를 계측하며 compute/transfer 세마포어 대기는
  5-C2·5-C3에서 같은 지표에 합산한다. 샌드박스 `--async-compute`·`--transfer-queue`,
  벤치마크 로그·JSON의 `queueWait`/`queueMs`와 설정 플래그를 함께 넣었다.
- **완료 조건:** 큐 생성·제출이 결정적이고, 그래픽스·compute 동기화가 검증 레이어에서 오류 없이 통과한다.
  미지원 환경에서 기존 그래픽스 큐 경로가 그대로 동작한다.
- **검증:** 전용 compute family만 있는 dzn에서 `--async-compute on --transfer-queue on` 실행 시
  transfer 큐 폴백 경고와 유효 기능(`transferQueue=off`)이 기록되고, 검증 레이어 오류 없이
  벤치마크가 `status=ok`로 끝났다. 단위 테스트는 engine·graphics·renderer·sandbox 모듈에서 통과했다.

### 5-C2 — 비동기 업로드 (완료)

- **목표:** staging 업로드를 전용 큐에서 수행하고, 그래픽스 프레임과 분리한다.
- **작업 내용:** 업로드 요청을 compute/transfer 큐에 제출하고, 그래픽스 draw가 해당 자원을 사용하기 전에 완료를 기다린다.
  업로드 중인 staging을 그래픽스가 덮어쓰지 않는다.
  프레임별 인스턴스·간접 입력·월드 오브젝트 데이터 업로드도 이 경로로 옮길 수 있게 한다.
- **구현:** `AsyncUploadQueue`가 16슬롯 링으로 업로드 배치를 묶어 transfer → compute → graphics 순 폴백 큐에 제출하고, 슬롯 fence가 신호된 뒤 staging을 해제한다. Vulkan 백엔드에 역할별 command pool, 공유 family concurrent buffer/image, 업로드 signal semaphore 제출과 `SubmitDesc::uploadWaitSemaphore` 대기를 추가했다. `MeshUploader::upload`는 버퍼 생성·staging 복사·command 기록·동기/비동기 제출 helper로 분리했고, 텍스처는 bindless descriptor 배열 갱신과 `vkCmdBlitImage` 그래픽스 큐 제약 때문에 해당 조건에서 동기 경로로 폴백한다. `FrameLoop`이 acquire 직후 `Renderer::flushUploads()`로 배치를 제출하고 그래픽스 submit으로 완료 세마포어를 기다린다. `FrameSample`/벤치마크 로그·JSON에 `upload CPU/GPU`, `uploadBytes`, `uploadCount`를 추가하고 업로드 슬롯 fence 대기를 `queue wait`에 합산했다.
- **완료 조건:** 업로드 중에도 그래픽스 프레임이 계속되고, `upload CPU/GPU`, `queue wait`를 기록한다.
  검증 오류 0.
- **검증:** WSLg/dzn에서 `--benchmark --present immediate --warmup 2 --frames 5 --log-level info --scene demo`를 기본·`--async-compute on`으로 실행해 `status=ok`, 검증 오류 0, `uploadCpu/uploadGpu` 지표와 JSON `uploadCpuMs/uploadGpuMs/uploadBytes/uploadCount` 기록을 확인했다. `tools/linux/verify-module.sh graphics/renderer/engine/sandbox` 테스트가 모두 통과했다.

### 5-C3 — 비동기 컴퓨트 (완료)

- **목표:** 후처리·데노이즈·업스케일 일부를 compute 큐에서 수행하고,
  GPU 컬링·간접 인수 작성이 재사용할 compute 제출·타임스탬프 기반을 만든다.
- **작업 내용:** compute 패스를 패스 그래프에 추가하고, 그래픽스 main 패스와의 배리어를 정한다.
  compute 큐 제출·세마포어 대기·`compute ms` 계측을 공통 경로로 만들고,
  `--async-compute on|off`로 같은 패스를 그래픽스 큐에서도 실행할 수 있게 한다.
- **구현:** `AsyncComputeQueue`가 16슬롯 command buffer·fence·timestamp pool을 관리하고 compute 완료 세마포어를 신호한다. `ComputePass`가 1x1 RGBA32F post-process gain storage image를 프레임 슬롯별로 만들고 `postprocess_gain.comp`을 실행하면, `RenderGraph`의 compute 도메인 패스가 `StorageWrite -> Sampled` 배리어로 `ScenePass` set 3에 연결된다. `SubmitDesc::computeWaitSemaphore`로 그래픽스 submit이 compute 완료를 기다리고, `FrameSample`/로그/JSON에 `computeCpu`, `compute`, `queueWait`, `computeQueueActive`, `computeDispatches`를 기록한다.
- **완료 조건:** compute 패스가 그래픽스 패스와 순서가 맞고, `compute ms`, `queue wait`를 기록한다.
  검증 오류 0.
- **검증:** WSLg/dzn에서 `--benchmark --present immediate --warmup 2 --frames 5 --log-level info --scene demo`를 `--async-compute off/on`으로 실행해 `status=ok`, 검증 오류 0, `graph order: compute,shadow,sky,scene,grid,copy`, `computeCpu/compute/queueWait` 로그와 JSON `computeCpuMs/computeMs/computeQueueActive/computeDispatches` 기록을 확인했다. `tools/linux/verify-module.sh`의 graphics·renderer·engine·sandbox 테스트가 모두 통과했다.

### 5-C4 — GPU 컬링·비동기 간접 인수 (완료)

- **목표:** 프러스텀 컬링과 간접 인수 작성을 GPU compute로 옮기고,
  5-B3의 동기 submit·CPU fence 대기·매 프레임 검증 readback을 측정 경로에서 제거한다.
- **작업 내용:** 월드 오브젝트의 bounds·transform·mesh·재질 정보를 프레임 슬롯 storage buffer에 올리고,
  컴퓨트 셰이더가 프러스텀 컬링과 순서 보존 compaction을 수행해 간접 draw 인수,
  draw별 오브젝트 레코드(storage buffer), visible count를 GPU에서 직접 작성하게 한다.
  `IndirectGpuWriter`는 전용 command buffer 동기 제출 대신 compute 큐 + 세마포어로 실행하고,
  프레임 N+1 슬롯을 프레임 N 그래픽스와 겹쳐 제출한다.
  CPU 비교·바이트 검증은 `--indirect-verify on|off`(기본 off)로만 수행하고,
  `drawIndirectCount`/`drawIndexedIndirectCount` 기능 탐지와 5-B3 폴백을 추가한다.
- **구현:** `indirect_cull.comp`이 월드 오브젝트 bounds·transform·재질·mesh 정보를 읽어 프러스텀 컬링하고, 순서 보존 compaction으로 plain/indexed 간접 인수·draw 오브젝트 레코드·visible count·소스 인덱스별 인수를 GPU에 작성한다. `IndirectGpuWriter`는 프레임 슬롯별 storage buffer를 지연 할당하고 기본 경로에서는 `AsyncComputeQueue` encoder에 compute를 기록해 CPU fence 대기·readback 없이 그래픽스 submit의 `computeWaitSemaphore`로 동기화한다. `--indirect-verify on`에서만 동기 compute submit·fence 대기와 CPU 바이트 비교(`mismatchBytes`)를 수행한다. `DeviceFeatures::drawIndirectCount`와 RHI/Vulkan `drawIndirectCount`/`drawIndexedIndirectCount`를 추가했고, 미지원 환경은 CPU 5-B3 간접 경로로 폴백한다. `--gpu-cull on`이면 Engine이 CPU `cull()`/배치 루프를 건너뛰고 전체 월드 오브젝트를 FrameContext로 넘긴다.
- **완료 조건:** `--indirect-verify on`에서 GPU 작성 결과가 CPU 경로와 같은 visible 집합·
  draw 인수(`mismatchBytes=0`)를 내고, 기본 측정 경로에는 CPU fence 대기·readback이 없다.
  검증 오류 0이며, `--gpu-cull on`에서 `cpu cull`과 `cpu record`가 5-B4 대비 감소하고
  `compute ms`·`queue wait`가 기록된다.
- **검증:** WSLg/dzn에서 `--scene demo`·`--scene objects --objects 1000`·`--scene instances --instances 32`를 `--gpu-cull on --indirect-verify on`으로 실행해 `mismatchBytes=0`, `status=ok`, 검증 오류 0을 확인했다. `--scene instances --instances 384` 캡처는 `--gpu-cull off/on` 모두 `maxDiff=0 diffPixels=0/921600`이었다. `--scene objects --objects 1000 --bindless off --instancing off --multidraw off --indirect on --async-compute on`에서 `--gpu-cull on`은 `cull` 구간이 없고 `cpu record` p50 3.691ms로 `--gpu-cull off` 4.039ms 및 5-B4 on 기준선 5.342ms보다 감소했으며 `compute p50=0.884ms`, `queueWait p50=0.009ms`를 기록했다. 기본 경로 로그에는 Validation Error가 없다.

### 5-C5 — 다중 간접 드로우 배치 (완료)

- **목표:** 오브젝트별 push constant와 draw 1회 제출을 없애고,
  배치당 한 번의 `drawIndirect`/`drawIndexedIndirect`(`drawCount > 1`)로 묶는다.
- **작업 내용:** per-object `ObjectRecord`를 push constant에서 프레임 슬롯 storage buffer/인스턴스 데이터로 옮기고,
  scene 셰이더가 `gl_DrawID`/`DrawIndex`로 draw별 레코드를 읽게 한다.
  GPU compaction 출력을 (pipeline kind, material set) 키로 안정 정렬해 연속 구간으로 만들고,
  구간마다 다중 간접 드로우를 제출한다. `--bindless off`에서는 material set이 바뀔 때마다 구간을 나눈다.
  RHI·Vulkan 번역에 `drawCount > 1` 간접 제출과 `--multi-indirect on|off` 스위치를 추가하고,
  리포트에 `draws`, 배치 수, `indirectDraws`, `instances / draw`를 남긴다.
- **구현:** `IndirectGpuWriter`가 소스를 (pipeline kind, mesh, material set) 키로 안정 정렬해 연속 구간으로 나누고, `indirect_cull.comp`이 구간별 순서 보존 compaction으로 간접 인수·오브젝트 레코드·구간 visible count를 작성한다. `ScenePass`는 구간마다 `drawIndirectCount`/`drawIndexedIndirectCount`로 `gl_DrawIDARB`(SPIR-V `DrawIndex`) 기반 오브젝트 레코드 storage buffer를 읽는 `scene_indirect.*`/`scene_pertexture_indirect.*` 파이프라인을 기록한다. `DeviceFeatures::shaderDrawParameters` 탐지·활성화와 `PipelineStage::VertexShader` 배리어를 추가했고, `--multi-indirect on`은 `--gpu-cull on`과 CPU 컬링 경로 모두에서 동작하며 미지원 환경은 5-B 경로로 폴백한다.
- **완료 조건:** 같은 visible 집합과 화면(허용 오차 안)을 유지하면서 `draws`가 배치 수로 줄고,
  `cpu record`·`cpu submit`이 5-B4 대비 감소하며 검증 오류 0이다.
  `--multi-indirect off`는 5-B 경로로 폴백한다.
- **검증:** WSLg/dzn에서 `--scene objects --objects 1000 --bindless off --instancing off --multidraw off --indirect on --gpu-cull on --multi-indirect on --indirect-verify on` 실행 시 `objects=1000 segments=1 visible=676 mismatchBytes=0`, `draws=1 batches=1 indirectDraws=1`을 확인했다. `--scene shadow-fixture --shadow off --multi-indirect on --indirect-verify on`은 `segments=2 visible=4 mismatchBytes=0`, `draws=2`였다. `--scene instances --instances 384` 및 `--scene demo --materials 8` 캡처 비교(bindless on/off, multi on/off)는 모두 `maxDiff=0 diffPixels=0/921600`이었다. `--scene objects --objects 1000 --bindless off --instancing off --multidraw off --indirect on --gpu-cull on --multi-indirect on --async-compute on`에서 `cpu record p50=2.464ms`, `cpu submit p50=0.077ms`로 5-B4 기준선(`cpu record p50=5.342ms`)과 같은 조건의 multi off(`4.013ms`, `0.116ms`)보다 감소했고 `compute p50=0.857ms`, `queueWait p50=0.010ms`를 기록했다. 모든 실행에서 검증 오류 0건이며, `--multi-indirect off`는 5-C4/5-B 경로로 폴백했다.
- **GPU 컬링 부채 (5-C6 확인, 해결):** 5-C6에서 확인한 100k GPU culling compute 병목(`indirect_cull.comp`의 single-lane workgroup과 32,768 소스 청크 dispatch로도 compute 29.8ms)과 GPU cull/multi 슬롯 190.0MiB를 해소했다. `local_size_x=64` workgroup 병렬 컬링과 shared memory exclusive scan 기반 순서 보존 compaction을 3단계 dispatch(블록 집계→구간 prefix scan→출력 압축)로 구현하고, 사용하지 않던 compacted plain/indexed 인수 버퍼를 제거해 슬롯을 182.0MiB(36버퍼)로 줄였다. 100k GPU cull multi compute 29.792→2.531ms, 단독 gpu cull 84.669→10.078ms, cpu multi 29.927→1.996ms로 재측정했고 [phase5-c6.md](../benchmarks/phase5/phase5-c6.md) 표·기본값 판단·§7을 갱신했다. `--multi-indirect off`와 미지원 환경의 5-B/5-C4 폴백은 유지한다.

### 5-C6 — 비동기·GPU 구동 측정 (완료)

- **목표:** 큐 구성·업로드 크기·compute·GPU 컬링·다중 간접 드로우 배치의 비용을 분리해 측정하고
  기본값과 게이트 C를 결정한다.
- **작업 내용:** `--async-compute on|off`, `--transfer-queue on|off`, `--indirect on|off`,
  `--gpu-cull on|off`, `--multi-indirect on|off`, `--indirect-verify on|off`, 업로드 바이트 스윕을 잰다.
  draw 수 스윕은 5-B4의 1k 수준을 넘어 10k·100k 오브젝트(Phase 4 기준선과 같은 조건 포함)까지 확장해
  submit/record 이득이 드러나는 구간을 찾는다.
  성능 표는 RelWithDebInfo(Release 계열)에서, 정확성·검증은 Debug+검증 레이어에서 300프레임/워밍업 90,
  present immediate(폴백 기록), 캡처 비교로 기록한다.
  `indirect draws`, 배치 수, `cpu cull`, `cpu record`, `cpu submit`, `gpu frame`, `compute ms`,
  `queue wait`, `upload CPU/GPU`, `memory`, 시각적 차이를 남긴다.
- **완료 조건:** 큐·컬링·배치 구성별 비교 표가 있고, 10k 이상 draw 스윕에서 5-B4 대비
  `cpu record`·`cpu submit` 감소가 수치로 확인되며, 그래픽스 프레임이 compute/transfer로 block되지 않고
  (`queue wait`가 프레임을 지배하지 않음), 300프레임 뒤 메모리 증가가 없고 검증 오류 0이다.
  각 경로의 기본값을 정한다.
- **구현:** [phase5-c6.md](../benchmarks/phase5/phase5-c6.md)에 RelWithDebInfo 30/60 성능 표(draw 스윕 1k/10k/100k, 큐 구성, 업로드 바이트 스윕)와 Debug 90/300 정확성·메모리 검증을 기록했다. 5-C6에서 `IndirectGpuWriter`의 GPU 컬링·multi 슬롯 버퍼 통계를 `indirectBuffers/Bytes/Allocations`와 `ResourceSnapshot`·stress frame-lifetime에 연결했고, 다중 간접 구간을 32,768 소스 청크로 나눠 compute dispatch를 병렬화했으며(`kIndirectMultiSegmentChunk`), RelWithDebInfo에서 세그먼트 폴트를 유발하던 `Mat4` 정렬 UB를 `alignas(16)`으로 수정했다.
- **결과:** 100k에서 5-B4 `indirect` 대비 `gpu_cull_multi`는 `cpu record` 35.07→15.58ms(-55.6%), `cpu submit` 0.152→0.126ms(-17.1%)이고, `cpu_multi`는 record 10.37ms·submit 0.075ms였다. 10k에서 `gpu_cull_multi`는 record 5.22→3.83ms, submit 0.092→0.069ms였다. `queue wait` p50은 0.002~0.003ms로 프레임을 지배하지 않았고, Debug 300프레임 캡처 비교 3쌍은 모두 `maxDiff=0`, 검증 오류 0, `mismatchBytes=0`이었다. stress frame-lifetime 300프레임은 `baselineRestored=true`, `indirect(buffers=32 bytes=199229504 allocations=32)`로 메모리 증가가 없었다. 5-C5 GPU 컬링 부채 해소(workgroup 병렬화) 후 재측정에서는 100k `gpu_cull_multi` record 12.68ms·compute 2.53ms, 슬롯 `indirect(buffers=36 bytes=190840896 allocations=36)`(182.0MiB)으로 갱신됐다.
- **기본값:** `indirect`, `gpuCull`, `multiIndirect`, `asyncCompute`, `transferQueue`, `indirectVerify` 모두 off(opt-in) 유지. 5-C5 GPU 컬링 부채 해소 후 100k GPU cull compute는 2.53ms(gpu cull multi)·10.08ms(단독)로 내려왔지만 GPU cull/multi 슬롯 182.0MiB(36버퍼) 메모리와 저부하 비용, dzn 전용 transfer family 부재 때문이다.
- **게이트 C:** **조건부 통과 — 5-D로 진행한다.** 정확성·검증 오류 0, 5-B4 대비 CPU record/submit 감소, `queue wait` 비지배, 300프레임 메모리 안정을 확인했다. 100k compute 병목은 기본값을 opt-in으로 두고 **5-C5 GPU 컬링 부채**로 등록했으며, 해소했다.

**게이트 C — IBL·환경 맵을 넣을 것인가**

- 비동기 큐·GPU 컬링·다중 간접 드로우가 검증되고, 검증 오류 0, 5-B4 대비 `cpu record`·`cpu submit` 감소와
  그래픽스 프레임 비차단이 문서에 → 5-D로 진행한다.
- `queue wait`가 크다 → 배리어·세마포어와 프레임 슬롯 이중화를 먼저 고친다.
- 업로드가 그래픽스를 block한다 → transfer queue 우선순위·버퍼 이중화를 먼저 고친다.
- compute 비용이 크다 → 컬링 dispatch 범위·후처리 compute 범위를 줄이고 측정 결과를 기록한다.
- 다중 간접 드로우 이득이 특정 draw 수에만 있다 → 기본값과 폴백 경로를 측정 결과로 정하고
  조건을 벤치마크 문서에 남긴다.

---

## 7. 5-D — IBL·환경 맵·후처리

**목표**: 환경 광원(큐브맵 irradiance·pre-filtered·BRDF LUT)과 화면 후처리(bloom·tonemap·FXAA·TAA)를 패스 그래프에 넣고, 품질·비용을 측정한다.

**제약**

- 환경 광원은 정적 큐브맵 하나에서 시작한다.
  카메라 시점 이동에 따른 반사는 큐브맵을 다시 굽지 않고 매 프레임 view 벡터로 계산한다.
  동적 환경 맵·파라락스 수정은 후보로 남긴다.
- 4-A5의 절차적 스카이박스는 환경 맵이 없을 때 fallback으로 유지한다.
  IBL이 준비되면 pre-filtered environment map을 배경으로 쓰고, `--skybox procedural|cubemap|off`로 비교한다.
- IBL 패스는 irradiance map(낮은 해상도)·pre-filtered environment map(밉 체인)·BRDF LUT(2D LUT)를 만든다.
- 후처리는 bloom·tonemap부터 시작하고, FXAA·TAA는 후보로 남긴다.
- 후처리 패스는 패스 그래프의 transient 자원·배리어를 따른다.
  present 직전에 tonemap을 적용한다.
- HDR 버퍼·톤매핑·exposure를 추가한다.
  색 공간(linear → 출력 형식)은 한 번만 변환한다.
- `--ibl on|off`, `--postprocess on|off`, 환경 맵 해상도 스윕으로 같은 빌드에서 비교한다.

**순서**: 5-D1 → 5-D2 → 5-D3 → 5-D4 → 5-D5 → 5-D6

### 5-D1 — 환경 광원 계약 (완료)

- **목표:** IBL 큐브맵·BRDF LUT의 생명주기와 샘플링 방식을 고정한다.
- **작업 내용:** `IBLProbe`(또는 동등한 추상화)를 두고, irradiance map·pre-filtered map·BRDF LUT를 만든다.
  해상도·밉 수·샘플 수를 정한다.
- **완료 조건:** 환경 맵이 재질의 base color/reflection과 배경 스카이박스에 반영되고, 검증 오류가 0이다.

### 5-D2 — 시점 의존 IBL 반사 (완료)

- **목표:** 카메라가 WASD·마우스로 움직일 때 금속 재질의 환경 반사가 현재 시점을 따라 즉시 갱신되게 한다.
- **작업 내용:** ScenePass가 매 프레임 갱신하는 world-space camera position·표면 world position·normal로
  `V`와 `R = reflect(-V, N)`를 계산해 pre-filtered cubemap을 샘플링한다.
  정적 큐브맵을 다시 굽지 않고 시점 변화만 반영하며, roughness에 따른 LOD와 BRDF LUT도 같은 시점 기준을 유지한다.
  고정 카메라와 이동 카메라(또는 `--camera-motion`) 캡처를 비교해 금속 구 반사가 달라지는지 검증하고,
  프레임마다 IBL 자원·descriptor를 재생성하지 않는지 확인한다.
- **완료 조건:** 같은 정적 환경 큐브맵에서 카메라 위치·방향을 바꾸면 금속 구의 반사 방향과 하이라이트가 달라지고,
  WASD 이동 중 반사가 끊기거나 이전 프레임 값에 고정되지 않으며, 검증 오류가 0이다.
  `--ibl off`에서는 반사가 사라지고 `--skybox procedural`에서도 재질의 시점 의존 IBL 반사는 유지된다.

### 5-D3 — IBL 패스 (완료)

- **목표:** irradiance·pre-filtered·BRDF 패스를 패스 그래프에 추가하고, 시작 시 CPU IBL 생성·동기 업로드 병목을 제거한다.
- **작업 내용:** 그래프에 IBL 패스를 넣고, main 패스에서 sampled로 읽는다.
  transient/persistent 배치를 정하고, 그래프 배리어로 순서를 보장한다.
  `IBLProbe` 생성 시 `generateIblProbeData()`의 CPU 적분과 이미지별 `submit + waitFence` 동기 업로드를 제거하고,
  GPU IBL 패스가 irradiance·pre-filtered·BRDF LUT를 생성해 persistent 자원에 1회 기록하도록 옮긴다.
  절차적 환경 큐브맵의 태양 성분은 제거하고, 금속 표면의 태양 하이라이트는 방향광 GGX 스페큘러만 담당한다.
  환경 맵은 하늘·지면의 확산·반사 환경광만 제공한다.
- **완료 조건:** IBL on/off 출력이 구분되고, 패스 순서·배리어가 검증 레이어에서 오류 없이 통과한다.
  시작 로그의 `sampler created` 뒤 CPU IBL 생성·동기 업로드로 인한 수 초 정지가 사라지고,
  금속 구의 태양 하이라이트는 방향광 GGX 스페큘러 하나만 보인다.

### 5-D4 — 후처리 패스 (완료)

- **목표:** bloom·tonemap을 패스로 추가하고, present 전에 적용한다.
- **작업 내용:** HDR render target·톤매핑·exposure를 추가한다.
  bloom은 밝은 영역 추출·블러·합성으로 구현한다.
- **완료 조건:** 후처리 on/off 출력이 구분되고, tonemap이 출력 형식 범위를 벗어나지 않으며, 검증 오류가 0이다.

### 5-D5 — IBL·후처리 측정 (완료)

- **목표:** IBL·후처리 on/off와 해상도를 바꿔 비용과 품질을 분리한다.
- **작업 내용:** `--ibl on|off`, `--postprocess on|off`, 환경 맵 해상도 스윕을 잰다.
  `ibl gpu`, `postprocess gpu`, `gpu frame`, `memory`, 시각적 차이를 기록한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 기본 설정이 프레임 예산 안에 있다.

### 5-D6 — 유지보수 게이트 (완료)

- **목표:** Phase 5에서 늘어난 bindless·간접·GPU 컬링·다중 간접 드로우·비동기·후처리 경로의 부채를 닫고 Phase 6으로 넘긴다.
- **작업 내용:** ASan/UBSan과 TSan stress를 그래픽스/컴퓨트 큐 동기화 경로에 적용한다.
  300프레임 수명 stress에서 bindless 힙·간접 버퍼·GPU 컬링/오브젝트 레코드 버퍼·환경 맵·후처리 자원이 기준 상태로 돌아오는지 확인한다.
  기능 탐지 표와 실제 실행 경로가 일치하는지 재확인하고, 파일·함수 크기·모듈 경계·벤치마크 회귀 임계값을 점검한다.
  남은 항목을 부채 등록부에 넣는다.
- **완료 조건:** sanitizer 오류 0, 수명 stress 통과, 프레임 중 힙·버퍼 재할당 0, 기준선 대비 p50/p95 회귀가 임계값 이내, 부채 등록부 갱신.

**Phase 5 완료 정의**

- [x] 같은 visible 집합·카메라·콘텐츠 해시에서 bindless·간접·GPU 컬링·다중 간접 드로우·per-object 경로가 비교된다.
- [x] GPU 컬링·다중 간접 드로우 경로가 같은 visible 집합·화면을 내며, 5-B4 대비 `cpu record`·`cpu submit` 감소가 수치로 확인된다.
- [x] 5-C5에서 남긴 GPU culling workgroup 병렬화 부채가 해소되고 100k 재측정 결과가 문서에 있다.
- [x] 미지원 기능이 폴백으로 내려가고, 기능 판정이 로그·리포트·문서에서 일치한다.
- [x] 그래픽스/컴퓨트/transfer 큐 동기화가 검증 레이어에서 오류 없이 동작한다.
- [x] IBL·후처리 on/off 품질 차이와 비용 표가 문서에 있다.
- [x] 카메라 이동 시 금속 재질의 IBL 반사가 시점에 따라 갱신되고, 정적 환경 맵만으로 검증된다.
- [x] Debug 검증 레이어 VUID/ERROR 0, ASan/UBSan 오류 0, TSan stress 통과.
- [x] 300프레임 수명 stress 후 자원 수·바이트가 기준 상태로 복귀한다.
- [x] Release/RelWithDebInfo 기준선과 Phase 4 회귀 결과가 같은 빌드에 있다.
- [x] Phase 6이 쓸 컴퓨트·볼류메트릭·자원 수명 계약이 문서에 있다.

**게이트 D — Phase 5 종료 및 Phase 6 인계**

- IBL·환경 맵·후처리가 검증되고, 검증 오류 0, 비동기 큐·간접 드로우·bindless 비용 표가 문서에 → Phase 5 완료.
- IBL 품질이 낮거나 비용이 크면 → 해상도·밉 수·샘플 수를 줄이고 후보로 남긴다.
- 후처리가 프레임을 지배하면 → bloom·tonemap 범위를 줄이고 FXAA·TAA는 Phase 6 이후 후보로 넘긴다.
- ray tracing · VRS · meshlet은 비용 근거가 생길 때 후속 후보로 기록한다.

---

## 8. 하지 않는 것

| 항목 | 이유 | 검토 시점 |
|---|---|---|
| ray tracing · 가변 셰이딩 비율(VRS) | 현재 병목과 무관하고, 하드웨어 지원이 불균일하다 | Phase 6 후보 |
| meshlet · 나나이트 스타일 culling | GPU 드로우 비용을 먼저 재고 비교한다 | Phase 6 후보 |
| 동적 환경 맵 · 파라락스 수정 | 정적 큐브맵 IBL부터 검증한다 | Phase 5 이후 |
| FXAA · TAA | bloom·tonemap 후처리 기준선이 먼저다 | Phase 6 후보 |
| 전역 조명(GI) · 리얼타임 반사 | 최소 직접광 + IBL부터 검증한다 | 후속 Phase |
| 물리 기반 카메라·초심도·모션 블러 | 렌더링 파이프라인 기준선이 먼저다 | 후속 Phase |
| 동적 바인드리스(런타임 힙 확장) | 정적 힙 상한부터 검증한다 | 측정 후 |
| 멀티 GPU · CUDA/OpenCL 인터럽 | 단일 GPU 그래픽스/컴퓨트 범위를 넘는다 | 미정 |

---

## 9. 미해결 — 결정 시점

| 질문 | 결정 시점 | 초안의 가정 |
|---|---|---|
| bindless 힙 상한은? | 5-A1 | 대상 환경의 descriptor 인덱스 상한에 맞춤 |
| 간접 버퍼 프레임 슬롯 수는? | 5-B1 | 16슬롯 링(`kFrameUniformSlots`와 동일, 스왑체인 이미지 수 이상) |
| GPU culling을 넣을 때? | 5-C4 | 5-B3 CPU 작성 경로를 기준선으로 두고 compute 큐·storage buffer로 전환 |
| 전용 transfer queue를 쓸 때? | 5-C2 | graphics queue 재사용, 업로드 병목 측정 뒤 |
| compute 패스 범위는? | 5-C3~C4 | 후처리 일부·업로드 + GPU 컬링·비동기 간접 인수, 프레임 파이프라이닝 |
| 다중 간접 드로우를 넣을 때? | 5-C5 | per-object push constant를 storage buffer로 옮긴 뒤 배치당 1회 제출 |
| 성능·정확성 측정 빌드는? | 5-C6 | 성능은 RelWithDebInfo, 정확성·검증은 Debug+검증 레이어 |
| 환경 맵 해상도 기본값은? | 5-D1 | irradiance 32, pre-filter 128, BRDF LUT 512 |
| 카메라 이동 시 반사 갱신은? | 5-D2 | 매 프레임 view·camera 위치로 `R = reflect(-V, N)` 재계산, 정적 큐브맵 재생성 없음 |
| 후처리 기본값은? | 5-D4 | bloom on, tonemap on, FXAA/TAA off |
| HDR 버퍼 형식을? | 5-D4 | 출력 형식과 호환되는 부동점 형식 |
| ray tracing을 언제 검토할 때? | 5-D 게이트 D 이후 | 비용 근거가 생길 때 Phase 6 후보 |

---

## 10. 참고 문서

- [phase4.md](phase4.md) — 패스 그래프·재질·그림자·인스턴싱 인계 조건
- [phase6.md](phase6.md) — 컴퓨트·볼류메트릭·천문학·데이터 인계 조건
- [README.md](README.md) — 트랙·유지보수 게이트·외부 라이브러리 정책
- [phase2.md](phase2.md) — AssetManager·SceneProxy·GPU 핸들 인계 조건
- [phase1.md](phase1.md) — 계측·기준선·이벤트·게이트 정책
- [pipeline.md](../design/03-pipeline/README.md) — 현재 프레임 기록·제출·리사이즈 순서
- [CODING_RULES.md](../CODING_RULES.md) — §9 Ownership, §10 API, §16 성능, §17 동시성, §19 구조
- [phase1-baseline.md](../benchmarks/phase1/phase1-baseline.md) — 10만 오브젝트 기준선과 한계
- [phase1-concurrency.md](../benchmarks/phase1/phase1-concurrency.md) — TSan·스트레스 검증 방법
- [phase1-profiler-overhead.md](../benchmarks/phase1/phase1-profiler-overhead.md) — 계측 ON/OFF 비용
- [issues/0001-dzn-d32-sfloat-depth-clear.md](../issues/0001-dzn-d32-sfloat-depth-clear.md) — dzn 깊이 clear 제약

---

## 11. 이 프로젝트의 가능한 방향성 — 과학 시각화(Scientific Visualization)

> 이 섹션은 "현재 phase 4까지의 렌더링 파이프라인을 바탕으로, 이 엔진을 어디까지 확장할 수 있는지"를 정리한 참조 문서다.
> 확정된 계획이 아니며, 모든 방향을 동시에 추진하라는 의미도 아니다.
> 프로젝트의 최종 목표를 "과학적 현상을 시각적으로 시뮬레이션하고 분석할 수 있는 엔진"으로 잡되, 한 번에 여러 분야를 다 넣으려 하면 볼륨이 너무 커져 중구난방이 된다.
> 아래를 참고해 phase 5에서 집중할 과학 시각화 서브 도메인 하나를 고르는 데 쓰기 바란다.

### 11.1 과학 시각화 서브 도메인

| 서브 도메인 | 핵심 앱 예시 | 엔진에 추가로 필요한 주요 레이어 | 렌더링 파이프라인 변경 |
|---|---|---|---|
| **천문학 시각화** | 블랙홀, 중력 렌즈링, 행성계 궤도, 증가 원반 | N-body 중력 솔버, 지오데식 적분, 광선 행진(Ray Marching), 고정밀 부동소수점, floating origin | 볼류메트릭, 커스텀 셰이딩, 고정밀 깊이 버퍼 |
| **유체 시뮬레이션 시각화** | SPH/격자 유체, 연기와 불, 액체 입자, 성운 | Compute 셰이더 프레임워크, 입자·격자 솔버, 볼류메트릭 렌더링, 고정밀 수학 | 볼류메트릭·레이 마칭, 고주파 업데이트 |
| **과학 데이터 볼류메트릭 시각화** | CT/MRI, 기후 데이터, 입자 물리, 기체 분포 | 볼류메트릭 렌더링, 전송 함수(tf), 등표면 추출(marching cubes), 멀티 해상도 볼륡 | 볼류메트릭 레이 마칭, 전송 함수 샘플러 |
| **입자 시스템 시각화** | 소행성대, 성간물질, 마법 이펙트, 먼지 | GPU 입자 업데이트 컴퓨트 셰이더, 인스턴스드 드로우, 포인트 스프라이트 | 인스턴싱, 포인트 스프라이트 패스 |

### 11.2 과학 시각화에 필요한 공통 기반

현재 phase 4~5까지의 코드(잡 시스템, 이벤트, 렌더 그래프, 재질, 그림자, GPU 구동)는 **모든 과학 시각화 서브 도메인에 공통으로 쓸 수 있는 기반**이다.
단, 다음과 같은 공통 확장이 선행돼야 phase 5에서 과학 시각화를 시작할 수 있다:

1. **Compute 파이프라인** — N-body 중력, 유체 솔버, 입자 업데이트 모두 GPU 컴퓨트가 필요하다.
2. **볼류메트릭 렌더링** — 유체, 블랙홀, 의료 데이터는 표면이 아니라 부피를 그린다.
   레이 마칭·볼류메트릭 텍스처가 필수다.
3. **고정밀 수학 및 좌표 시스템** — 천문 단위 거리에서는 float32 정밀도가 붕괴되므로 floating origin, 고정밀 부동소수점(double), 지오데식 적분이 필요하다.
4. **과학 데이터 파이프라인** — CSV·FITS·HDF5·DICOM 등 과학 포맷 읽기, 전송 함수(tf) 매핑, 색상 맵(colormap) 적용이 필요하다.

### 11.3 볼륨·범위 경고 (중요)

천문학·유체·의료 데이터·입자 시스템을 **하나의 엔진에서 모두 지원하려면** 코드베이스가 급격히 커진다.
각 서브 도메인이 요구하는 추상화 계층과 수학이 서로 다르기 때문이다:

- 천문학 시각화는 **궤도 역학 + 중력 렌즈링 + 고정밀 좌표**
- 유체 시각화는 **Navier-Stokes 솔버 + 입자 격자 + 볼류메트릭**
- 의료 데이터 시각화는 **볼류메트릭 레이 마칭 + 전송 함수 + 멀티 해상도**
- 입자 시스템 시각화는 **GPU 입자 업데이트 + 인스턴스드 드로우**

따라서 다음 두 가지 전략 중 하나를 고르는 것을 추천한다:

| 전략 | 설명 | 장점 | 단점 |
|---|---|---|---|
| **하나만 깊게** | 서브 도메인 하나를 선택해 phase 5~에서 집중 구현 | 볼륨 관리 가능, 빠른 가시적 결과 | 다른 서브 도메인은 지원 불가 |
| **공통 기반만 먼저** | Compute + 볼류메트릭 + 고정밀 수학만 먼저 만들고, 서브 도메인별 확장은 별도 모듈/앱으로 분리 | 모든 서브 도메인 확장 가능, 기반 재사용 | 각 서브 도메인 전용 코드는 아직 없음 |

**권장:** phase 4 완료 후 가장 만들고 싶은 과학 시각화 서브 도메인 하나를 고르고, 그 도메인에 필요한 전용 레이어만 phase 5에 넣는다.
나중에 다른 서브 도메인을 추가할 때는 기존 코드를 뜯어 고치는 대신, 모듈(플러그인/앱 단위)으로 분리해 추가하는 것이 볼륨 통제를 유지하는 길이다.

### 11.4 phase 5 후보 요약

| 후보 | 우선 순위 | 근거 |
|---|---|---|
| Compute 셰이더 프레임워크 | 높음 | 천문학·유체·입자 시스템 모두 필요 |
| 볼류메트릭 렌더링 (레이 마칭) | 높음 | 유체·블랙홀·의료 데이터 모두 필요 |
| N-body 중력 솔버 | 높음 | 천문학 시뮬레이션의 핵심 |
| 고정밀 수학 / floating origin | 높음 | 천문 단위 거리 정밀도 붕괴 방지, 7-B0 단위 계약과 연결 |
| 과학 데이터 포맷 파서 (FITS·HDF5·DICOM 등) | 중간 | 과학 데이터 입력 파이프라인 (6-C) |
| 전송 함수(tf) · 컬러맵 시스템 | 중간 | 볼류메트릭 시각화에 필수 |
| 입력 · UI · 선택 | 높음 | 창에서 직접 조작·탐색하는 과학 앱의 기본 (7-A, 7-D) |
| ECS / 씬 그래프 | 낮음 | 최소 씬 모델로 충분, 전체 ECS는 게임 전용에 가까움 |
| 오디오 | 낮음 | 순수 과학 시각화 앱에는 보조적 |

이 문서는 phase 4의 끝에서 프로젝트의 가능한 지평을 보여주기 위한 것이다.
어느 서브 도메인을 선택하더라도 **측정 → 최적화 → 게이트**라는 phase 1~4의 원칙은 그대로 적용된다.
