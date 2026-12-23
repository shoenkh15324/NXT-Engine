# Phase 4 — 조명과 다중 패스

> **목표**: 단일 삼각형 패스를 **선언된 패스 그래프**로 바꾸고, 재질·조명·그림자를 그 위에 얹은 뒤, draw 제출 비용을 측정으로 줄인다.
> 최종 산출물은 "PBR 렌더러"가 아니라 **패스 의존성과 프레임 자원 수명의 계약, 재질 데이터의 경계, 재현 가능한 다중 패스 기준선**이다.

**상태**: 완료 (4-A0~4-D5, 2026-12-21 기준).
Phase 4의 모든 서브스텝과 게이트가 완료되어 결과가 [phase4-baseline.md](../benchmarks/phase4/phase4-baseline.md)와 [phase4-maintenance.md](../benchmarks/phase4/phase4-maintenance.md)에 정리되어 있습니다.
처음 읽는 분은 [NXT Engine 아키텍처](../design/01-overview/architecture.md)의 Phase 4 렌더링 아키텍처를 먼저 보고, 이 문서에서 각 단계의 계약과 완료 조건을 확인하면 됩니다.

---

## 1. 마일스톤과 게이트

| 마일스톤 | 답하려는 질문 | 산출물 |
|---|---|---|
| **4-A 렌더 그래프** | 패스 의존성과 자원 수명을 프레임 단위로 표현할 수 있나? | RenderGraph, transient 자원, 배리어, 2-pass 증명, 기본 환경(스카이박스·그리드), 앱 공통 라이브러리 분리 |
| **4-B 재질·조명** | 표면과 빛을 데이터로 표현할 수 있나? | Material, descriptor, 방향광, 최소 BRDF |
| **4-C 그림자** | 빛 시점의 깊이를 본 패스에서 쓸 수 있나? | shadow pass, 광원 행렬, bias, comparison sampler |
| **4-D draw 호출 절감** | 10만 오브젝트의 제출 비용을 줄일 수 있나? | instancing/batching, 비교 표, Phase 5 인계 |

```text
Phase 3 인계 → 4-A → [게이트 A] → 4-B → [게이트 B] → 4-C → [게이트 C] → 4-D
            그래프·수명         재질·조명         그림자·동기화       제출 비용
```

정확성·수명 게이트를 통과하지 못하면 다음 단계로 넘어가지 않는다.
성능 미달은 측정 구간과 원인을 기록하고, 해당 단계의 범위를 줄여 다시 검증한다.

### 착수 게이트 — Phase 3 인계

- Phase 3의 카메라·투영·변환·깊이 버퍼 계약이 닫혀 있어야 한다.
  3D 카메라·원근 투영·월드 변환·깊이 테스트가 검증되어야 한다.
- Phase 3 기준선을 같은 빌드·환경에서 다시 잴 수 있어야 한다.
  기존 10만 삼각형 모드는 회귀 비교용으로 유지한다.
- ** 입력·카메라 경로만 바꾸므로 렌더 그래프 계약과 독립이다.
  4-A5의 런타임 단축키(F1~F3 환경, Home 프레이밍, R 복귀)는 해당 키만큼 입력 확장을 전제로 한다.
- `src/nxt/renderer/graph/render_graph.hpp`와 `material/material.hpp`는 아직 없다.
  이 Phase에서 계약부터 신설하고 CMake에 등록한다.
  `passes/render_pass.hpp`는 플레이스홀더 주석뿐이므로 이 Phase에서 패스 계약을 신규 정의한다.
- `engine/scene`의 scene graph · component 체계는 이 Phase의 전제가 아니다.
  Phase 2의 SceneProxy와 정적 씬으로 시작한다.
- baseline 부채 중 깊이 캡처 없음은 4-A4 offscreen 경로에서 재검토하고, 전수 clang-format 위반 16파일은 착수 시점에 별도 정리 커밋으로 처리할지 확정한다.
- Phase 3 핵심 계약(3-A~3-D)과 3-E1은 완료됐으므로 착수할 수 있다.
  다만 그래프 계약은 실제 재질·그림자 패스를 얹을 때 드러나므로, 게이트 A(2-pass 증명) 전에는 재질 단계로 진행하지 않는다.

---

## 2. 공통 원칙

| 원칙 | 계약 |
|---|---|
| **선언과 실행 분리** | 패스는 읽기·쓰기와 usage를 선언하고, 그래프가 순서와 배리어를 정한다. 실행은 한 그래픽 큐에서 한다 |
| **자원 수명 명시** | persistent 자원은 소유자가, transient 자원은 프레임 그래프가 소유한다. 프레임 밖으로 나가는 transient 핸들을 만들지 않는다 |
| **RHI 경계 유지** | renderer · graph는 Vulkan 타입과 헤더를 모른다. 이미지·버퍼·샘플러는 RHI 핸들로만 다룬다 |
| **재질은 데이터, 파이프라인은 캐시** | 재질 값은 descriptor · uniform으로, 파이프라인은 상태 키로 만든다. 오브젝트마다 파이프라인을 만들지 않는다 |
| **빛은 하나부터** | 방향광 하나, 그림자 맵 하나로 시작한다. CSM · 점광 · 스팟 · IBL은 측정 뒤 후속 Phase로 넘긴다 |
| **측정 후 최적화** | batching · instancing은 draw 비용을 잰 뒤에만 넣는다. indirect · GPU driven은 Phase 5 후보로 남긴다 |
| **정확성 먼저** | 다중 패스·배리어·descriptor 수명은 검증 레이어 ON에서 먼저 닫는다. 성능 판정은 검증 OFF에서 한다 |
| **기존 경로 유지** | 10만 삼각형 모드와 Phase 3 콘텐츠 모드를 같은 빌드에서 전환·비교할 수 있게 둔다 |

### 계층과 데이터 흐름

```text
content/                        런타임 콘텐츠
   ↓ platform 파일 읽기
assets                          CPU 메시·텍스처·재질 서술
   ↓ 핸들
engine/scene                    논리 씬·조명·전환 정책
   ↓ SceneProxy
renderer/world                  GPU Mesh·Texture·Material
   ↓
renderer/graph                  패스 선언·의존성·transient 자원
   ↓
renderer/passes                 shadow · scene · copy 기록
   ↓
graphics/backends/vulkan        이미지·버퍼·배리어·제출
   ↓
화면
```

`renderer`는 `vk::`를 모르고, 그래프는 특정 백엔드를 모른다.
`engine`은 graphics 핸들을 보관하지 않는다.
조명·재질의 **정책**은 engine에, **GPU 표현**은 renderer에 둔다.

### 패스와 자원 수명

- 패스는 이름, 읽기·쓰기 자원, 각 자원의 usage, 실행 콜백을 가진다.
- 자원은 **persistent**(swapchain 이미지, 재질 텍스처, 그림자 맵)와 **transient**(offscreen color/depth)로 나눈다.
- transient 자원의 수명은 한 프레임이다.
  마지막 읽기가 끝난 뒤에만 다음 용도로 재사용한다.
- 첫 구현은 메모리 aliasing을 하지 않는다.
  서로 다른 자원은 서로 다른 메모리를 쓴다.
- 배리어는 선언된 usage 전이에서만 만든다.
  그래프 밖에서 몰래 layout을 바꾸지 않는다.

---

## 3. 지표와 판정

| 지표 | 정의 |
|---|---|
| `graph compile` | 이번 프레임 그래프를 만들고 순서·배리어를 확정하는 CPU 시간 |
| `pass count` | 컴파일된 그래프의 패스 수 |
| `barrier count` | 프레임에 기록한 이미지·버퍼 배리어 수 |
| `transient bytes` | 프레임 그래프가 잡은 transient 자원의 최대 바이트 |
| `cpu record` | 그래프 컴파일 이후 명령 기록에 쓴 CPU 시간 |
| `cpu submit` | 제출 호출에 쓴 CPU 시간 |
| `gpu frame` | timestamp start → end. Phase 1과 같은 정의 |
| `gpu pass` | 패스별 timestamp 차이. 지원하지 않으면 `n/a`로 표시 |
| `draw calls` | 제출한 draw 수 (visible / total) |
| `batches` | instancing으로 묶인 draw 수 |
| `batch cpu` | visible 목록에서 배치 목록을 만드는 CPU 시간 |
| `instances / draw` | draw 하나가 그리는 인스턴스 수의 중앙값 |
| `material binds` | 프레임에 묶은 재질 descriptor 수 |
| `descriptor updates` | 프레임에 갱신한 descriptor 수 |
| `pipeline count` | 살아 있는 파이프라인 수. 프레임 중 생성 수는 따로 센다 |
| `shadow gpu` | 그림자 패스의 GPU 시간 |
| `shadow resolution` | 그림자 맵 한 변의 픽셀 수 |
| `memory` | 재질·메시·그림자·transient별 현재/최대 바이트와 생존 개수 |

- 프레임 지표는 워밍업 60프레임을 제외하고 중앙값·p95로 기록한다.
- `graph compile`과 `cpu record`를 합쳐서 하나로 보고하지 않는다.
  그래프 비용이 프레임 예산을 잡아먹는지 따로 판단할 수 있어야 한다.
- GPU 패스 시간은 timestamp를 우선 쓰고, 지원하지 않는 장치에서는 그 사실을 표에 남긴다.
- draw 호출 절감 비교는 **같은 visible 집합, 같은 카메라, 같은 콘텐츠 해시**에서 한다.
  컬링을 끄고 비교하면 배치 효과와 컬링 효과가 섞인다.
- 성능 판정은 Release/RelWithDebInfo에서 한다.
  Debug + 검증 레이어는 정확성 검증에 쓴다.
- 해상도, present 방식, 그림자 해상도, 재질 수, 콘텐츠 해시, CPU/GPU/드라이버/컴파일러를 결과와 함께 기록한다.
- 프레임 p95 목표, transient 상한, 그림자 비용 상한은 4-A1 · 4-C1에서 정해 고정한다.

---

## 4. 4-A — 렌더 그래프

**목표**: 패스의 읽기·쓰기 선언에서 실행 순서와 자원 전이를 만들고, 단일 패스 경로를 다중 패스 경로로 바꿔도 출력이 같은지 증명한다.

**제약**

- 첫 구현은 **프레임마다 그래프를 새로 만드는 선언 목록**이다.
  캐시는 측정 후에만 넣는다.
- 패스는 이름, 읽기·쓰기 자원, usage, 실행 콜백을 가진다.
- usage는 최소 집합으로 시작한다: `ColorAttachment`, `DepthRead`, `DepthWrite`, `Sampled`, `TransferSrc`, `TransferDst`, `StorageRead`, `StorageWrite`.
- 자원은 persistent와 transient로 나눈다.
  persistent는 그래프 밖 소유자가 import한다.
- 한 그래픽 큐, 한 스레드 기록.
  async compute·전용 transfer queue는 만들지 않는다.
- 배리어는 선언된 usage 전이에서만 만든다.
  자동 추적 범위를 넘는 마법을 넣지 않는다.
- 메모리 aliasing은 하지 않는다.
  transient는 풀에서 재사용만 한다.
- 기존 메인 패스 경로를 범용 `ScenePass`로 이관해 첫 패스 노드로 올리고 **동작 동일성**을 먼저 증명한다.

**순서**: 4-A0 → 4-A1 → 4-A2 → 4-A3 → 4-A4 → 4-A5 → 4-A6

### 4-A0 — 렌더 경로 정리 (완료)

- **목표:** 그래프를 얹기 전에 현재 단일 패스 경로의 경계·캐시·수명을 정리한다.
- **작업 내용:** `FrameContext`·`RenderPass` 계약을 정한다.
  현재 사실상 메인 씬 패스인 `TrianglePass`는 이름과 책임이 Phase 1에 머물러 있으므로, 범용 `ScenePass`로 이관하고 은퇴시킨다.
  파이프라인 생성·캐시, 메시 없는 오브젝트용 단위 삼각형 폴백, 오브젝트별 바인딩과 드로우 기록을 분리 지점 기준으로 옮기되, clip 공간 10만 삼각형 회귀 경로는 유지한다.
  새 패스의 인터페이스는 4-A1 계약이 확정된 뒤 그 계약에 맞춰 적용한다.
  파이프라인 생성 경로를 먼저 점검한다.
  현재 Vulkan 파이프라인 캐시는 쓰지 않으며 renderer 차원의 상태키 캐시도 없으므로, 중복 생성·중복 등록이 실제로 있는지 측정으로 확인하고 있을 때만 제거한다.
  셰이더 리플렉션 도입 수단(SPIR-V 직접 파싱 범위인지 외부 라이브러리인지)은 외부 의존성 정책을 따라 확정하고, uniform·binding layout 불일치를 시작 시 명시적 오류로 만든다.
  4-A4의 이송 경로는 기존 `blitImage` 재사용을 우선 검토한다.
  300프레임 수명 stress와 ASan/UBSan을 이 경로에 먼저 적용한다.
- **완료 조건:** 기존 삼각형·메시 씬의 출력과 draw 수가 이전과 같고, 프레임 중 파이프라인 생성·중복 리소스 등록이 0이며, layout 불일치가 조용히 지나가지 않는다.
  `TrianglePass`는 남아 있지 않고 그 책임은 `ScenePass`가 맡으며, clip 공간 10만 삼각형 회귀 경로도 유지된다.
  300프레임 뒤 자원 수·바이트가 기준 상태로 돌아온다.

### 4-A1 — 패스·자원 계약 (완료)

- **목표:** 그래프에 무엇을 선언하고, 어떤 입력을 거부할지 고정한다.
- **작업 내용:** `RenderGraph`에 패스 서술과 자원 서술을 둔다.
  컴파일은 의존성 위상 정렬, 순환·누락 생산자·중복 쓰기 거부, 같은 의존성의 선언 순서 유지까지 맡는다.
  4-A0에서 이관한 `ScenePass`는 이 계약에 맞춰 첫 패스 노드로 노출한다.
  persistent import와 transient create API를 구분한다.
- **완료 조건:** 순환·누락·중복 쓰기가 명시적 오류로 거부되고, 같은 선언은 항상 같은 순서로 컴파일된다.
  순서를 검증하는 단위 테스트가 있다.

### 4-A2 — transient 자원과 배리어 (완료)

- **목표:** 프레임 안에서만 사는 자원을 안전하게 재사용하고, 필요한 전이만 기록한다.
- **작업 내용:** 자원 서술을 키로 하는 프레임 로컬 풀을 둔다.
  첫 쓰기부터 마지막 읽기까지를 수명으로 삼고, 마지막 사용 뒤에만 재사용한다.
  자원별 마지막 usage를 추적해 패스 앞에 배리어를 만든다.
  초기 layout과 present·copy를 위한 최종 layout도 명시한다.
- **완료 조건:** 읽기 전 쓰기·쓰기 후 읽기·color→sampled·depth read/write 전이가 검증 레이어에서 오류 없이 통과한다.
  배리어 수와 transient 바이트가 리포트에 남고, 300프레임 뒤에도 transient 메모리가 증가하지 않는다.

### 4-A3 — 프레임 통합 (완료)

- **목표:** 기존 프레임 루프에서 그래프를 실행한다.
- **작업 내용:** `Renderer::record`가 `FrameContext` · `World` · 패스 목록으로 그래프를 만들고 기록한다.
  `FrameLoop`의 acquire · submit · present 순서는 바꾸지 않는다.
  `graph` Profiler 구간을 `record`와 분리하고, 패스 수·배리어 수·transient 바이트를 리포트에 추가한다.
  `frame:` 로그는 기존 필드를 유지하고 새 필드를 끝에 덧붙인다.
- **완료 조건:** 기존 삼각형 씬의 출력과 draw 수가 그래프 이전과 같고, `graph compile` · `pass count` · `barrier count`가 로그에서 읽힌다.

### 4-A4 — 다중 패스 증명 (완료)

- **목표:** 두 패스가 자원을 통해 연결되는 경로를 실제로 만든다.
- **작업 내용:** 씬 color를 transient offscreen 이미지에 그리고, fullscreen copy 패스로 swapchain에 옮긴다.
  셰이딩은 바꾸지 않아 그래프만의 차이를 본다.
  이송은 4-A0에서 확인한 기존 `blitImage` 재사용을 우선하고, 대상 형식·layout에서 쓸 수 없으면 최소 image copy 명령을 추가한다.
  copy 패스는 color 패스 뒤에만 실행되고, transient 이미지는 다음 프레임에 남지 않는다.
- **완료 조건:** 2-pass 출력이 직접 그린 경로와 3-D0-2의 프레임 비교 도구(허용 오차)로 일치하고, 검증 레이어 오류가 0이며, 패스 순서가 로그와 일치한다.

### 4-A5 — 기본 환경(스카이박스·그리드·기준면) (완료)

- **목표:** 단색 배경 대신 3D 씬의 방향·스케일·원점을 읽을 수 있는 기본 환경을 만든다.
  과학 시뮬레이션에서 "어디가 위이고, 한 칸이 몇 미터인지"를 화면에서 바로 알 수 있어야 한다.
- **작업 내용:** 첫 스카이박스는 **절차적 하늘(그라디언트·지평선)** 로 시작한다.
  fullscreen triangle과 inverse view-projection으로 배경을 그리고, depth write는 끄고 불투명 지오메트리 뒤에 둔다.
  큐브맵·HDR 환경 맵·IBL은 5-D에서 얹는다.
  그리드는 셰이더 기반 평면 그리드로 시작한다.
  minor/major 선, 거리 페이드, 지면(X/Z) 축 색, 원점 마커를 지원하고 `--grid-scale`로 1m·10m 단위를 바꾼다.
  기준면·축·스케일 라벨은 7-B0의 단위 규약과 맞춘다.
  프리셋은 하늘 색과 그리드 명도만 바꾼다.
  dark는 어두운 남색 하늘(천정 (0.02, 0.03, 0.08), 지평선 (0.10, 0.13, 0.20), 아래쪽 (0.05, 0.06, 0.09))에 옅은 그리드를 쓴다.
  neutral은 중립 회색 하늘(천정 (0.35, 0.42, 0.55), 지평선 (0.70, 0.75, 0.82), 아래쪽 (0.45, 0.47, 0.50))에 기본 명도 그리드를 쓴다.
  scientific은 대비가 강한 하늘(천정 (0.10, 0.30, 0.70), 지평선 (0.85, 0.90, 0.95), 아래쪽 (0.55, 0.58, 0.60))에 또렷한 축 색 그리드를 쓴다.
  `--skybox on|off`, `--grid on|off`, `--env <dark|neutral|scientific>`는 시작 초기값으로 둔다.
  실행 중 전환은 단축키로 한다.
  `F1`은 그리드, `F2`는 스카이박스를 켜고 끈다.
  `F3`은 환경 프리셋을 dark → neutral → scientific 순서로 순환한다.
  스카이박스가 꺼져 있어도 프리셋 선택 자체는 순환한다.
  `Home`은 씬 전체가 보이게 프레이밍한다.
  `R`은 처음 카메라 자세와 속도 배율 1.0으로 되돌린다.
  환경 토글(F1~F3)과 복귀 조작(Home·R)은 카메라 이동 조작(WASD+마우스)과 분리해 둔다.
  입력 확장은 F1·F2·F3·Home·R 다섯 키만 더한다.
  전환할 때는 상태를 로그에 남긴다.
  스카이박스·그리드는 패스 그래프의 패스로 넣고, 프레임 중 파이프라인·자원을 새로 만들지 않는다.
- **완료 조건:** 스카이박스·그리드 on/off가 화면 해시로 구분되고, 실행 중 F1/F2/F3 전환과 Home 프레이밍·R 복귀가 로그와 해시 차이로 확인되며, 깊이 관계가 올바르며(그리드가 오브젝트 앞/뒤에서 정확히 가려짐), 검증 오류가 0이다.
  3-D0-2의 프레임 비교 도구로 환경 on/off를 판정하고, 프레임 비용이 예산 안에 있다.

### 4-A6 — 앱 공통 라이브러리 분리 (완료)

- **목표:** 두 번째 앱이 생겨도 샌드박스의 파일들을 전부 옮기지 않도록 앱 공통 기능을 분리한다.
- **작업 내용:** `shader_loader`, `logging`, `capture`를 `apps/common/` 라이브러리(`nxt_app_common`)로 옮긴다.
  옵션 파서 프레임워크만 `apps/common/cli/`로 떼고, 샌드박스 플래그 정의는 `apps/sandbox/`에 남긴다.
  데모 씬, 스트레스 시나리오, 벤치마크 리포트는 샌드박스 전용이므로 옮기지 않는다.
  공통 코드는 `src/nxt/`가 아니라 `apps/common/`에 둔다.
  앱은 엔진 위에서 엔진을 부르는 쪽이라, 공통 코드를 엔진 아래로 옮기면 의존 방향이 거꾸로 된다.
  셰이더 컴파일·복사 규칙은 CMake 함수로 뽑아 다음 앱이 재사용하게 한다.
  이 단계에서는 동작을 바꾸지 않는다.
- **완료 조건:** 샌드박스가 `nxt_app_common`을 링크해 지금과 같은 인자와 출력을 내고, 샌드박스 테스트가 새 위치를 참조해 통과하며, 두 번째 앱을 같은 방식으로 얹을 수 있다.

**게이트 A — 재질을 얹을 것인가**

- 순서가 결정적이고, 순환·누락·중복 쓰기가 거부되며, 검증 오류 0, 2-pass 출력 일치, transient 메모리 상한 유지 → 4-B로 진행한다.
  스카이박스·그리드는 그래프 계약과 독립이므로 게이트 A를 막지 않으며, 완료 여부는 Phase 4 완료 정의에서 판정한다.
  앱 공통 라이브러리 분리(4-A6)도 게이트 A를 막지 않는다.
- `graph compile`이 프레임 예산을 잡아먹는다 → 선언 시그니처 캐시 또는 정적 그래프 1회 컴파일을 검토한다.
  측정 전 캐시를 넣지 않는다.
- 배리어 누락·검증 오류 → 4-A2를 먼저 고친다.
  재질을 얹어 증상을 숨기지 않는다.
- transient 메모리가 계속 증가 → 풀 수명 버그다.
  aliasing으로 덮지 않는다.

---

## 5. 4-B — 재질과 조명

**목표**: 표면 속성과 방향광을 데이터로 표현하고, 재질 수가 늘어도 파이프라인과 descriptor가 폭발하지 않게 한다.

**제약**

- 방향광 하나.
  카메라는 Phase 3의 이동식 카메라를 그대로 쓴다.
  점광·스팟·환경광(IBL)은 넣지 않는다.
- 재질은 base color · metallic · roughness · base color texture로 시작한다.
  normal map · emissive · transparency는 이 단계에서 넣지 않는다.
- 정점 노멀을 입력으로 요구한다.
  없는 메시는 flat normal로 대체하고 그 사실을 로그로 남긴다.
- base color texture는 sRGB로 읽어 linear에서 계산한다.
  현재 스왑체인은 sRGB 형식을 우선 선택하므로, 출력 변환을 하드웨어가 맡는지 셰이더 명시 변환이 필요한지를 4-B1에서 확정한다.
- 재질 base color 텍스처는 2-B의 비동기 요청 경로를 그대로 쓴다.
  메인 스레드에서 파일을 읽거나 디코딩하지 않고, GPU 준비 전에는 예약 핸들의 fallback으로 그린다.
- 재질 descriptor는 재질 단위로 둔다.
  bindless·descriptor indexing은 쓰지 않는다.
- 파이프라인 키에 재질 스칼라 값을 넣지 않는다.
  키는 정점 layout · 셰이더 · 부착물 형식 · depth/blend 상태다.
- 투명·알파 정렬은 넣지 않는다.
  모두 불투명으로 그린다.

**순서**: 4-B1 → 4-B2 → 4-B3 → 4-B4

### 4-B1 — 재질 계약과 입력 (완료)

- **목표:** CPU 재질 서술과 GPU 재질 표현의 경계를 고정한다.
- **작업 내용:** `MaterialDesc`(이름, base color factor, metallic, roughness, texture 핸들)와 세대가 있는 `MaterialHandle`을 둔다.
  assets/engine은 CPU 서술을 소유하고, renderer는 GPU descriptor·uniform을 소유한다.
  메시 로더에 NORMAL을 추가해 `CpuVertex`와 CPU→GPU 정점 레이아웃을 넓히고, 없는 경우 CPU 메시 생성 시점에 flat normal로 대체해 넣는다.
  `SceneObject`에서 `SceneProxy`로 넘어가는 변환 경로(addObject·메시 게시)에 재질 핸들을 실어 나른다.
  색 공간과 factor의 단위를 문서화한다.
- **완료 조건:** 같은 메시에 서로 다른 두 재질을 적용하면 결과가 다르고, 텍스처 누락은 대체 색으로 끝나며, 무효 핸들은 거부된다.
  노멀 fixture에서 방향이 기대값과 일치한다.

### 4-B2 — descriptor와 파이프라인 (완료)

- **목표:** 재질이 늘어도 descriptor 갱신과 파이프라인 생성이 프레임마다 반복되지 않는다.
- **작업 내용:** 프레임 공통 uniform(카메라·조명)과 재질 descriptor의 set 구성을 정한다.
  descriptor 풀 또는 재질별 persistent set을 두고, in-flight 프레임에서 쓰는 set을 덮어쓰지 않는다.
  파이프라인은 상태 키 → 파이프라인 캐시로 만들고 종료 시 해제한다.
  `material binds` · `descriptor updates` · `pipeline count`를 센다.
- **완료 조건:** 재질 N개에서 재질 set 수가 N 이하이고, 프레임 중 파이프라인 생성이 0이며, in-flight descriptor 덮어쓰기와 검증 오류가 없다.

### 4-B3 — 방향광과 셰이딩 (완료)

- **목표:** 방향광 하나로 표면의 밝기와 재질 차이를 표현한다.
- **작업 내용:** 방향광 서술(방향·색·세기)은 engine/scene이 소유하고 프레임 uniform으로 넘긴다.
  Lambert diffuse와 최소 GGX specular를 쓰고, ambient는 상수 하나로 둔다.
  정점 노멀을 정규화해 사용하고, normal map은 쓰지 않는다.
  샌드박스에 `--lighting on|off`를 두어 조명 비용과 출력 차이를 비교한다.
- **완료 조건:** 조명 on/off가 시각적으로 구분되고, roughness·metallic이 다른 두 재질이 구분되며, 중간 회색 fixture의 색 공간이 기대값과 일치한다.

### 4-B4 — 재질·조명 측정 (완료)

- **목표:** 재질 수와 조명이 프레임 비용에 미치는 영향을 분리한다.
- **작업 내용:** 재질 1개와 8개, 조명 on/off를 같은 카메라·콘텐츠에서 비교한다.
  샌드박스에 `--materials N`을 두어 재질 수를 바꾼다.
  `material binds`, `descriptor updates`, `pipeline count`, `cpu record`, `gpu frame`을 기록한다.
- **완료 조건:** 재질 수에 따른 비용 표가 있고, 프레임 중 파이프라인 생성이 0이며, descriptor 갱신 수가 재질 수에 비례해 매 프레임 반복되지 않는다.
- **측정 결과:** [phase4-b4.md](../benchmarks/phase4/phase4-b4.md) — 재질 1/8 × 조명 on/off를 3회씩 비교했다.
  `materialBinds=1/8`, `descriptorUpdates=18/21`(프레임 중 불변), `pipelines=2`, `pipelineCreates=0`을 확인했다.

**게이트 B — 그림자를 얹을 것인가**

- 재질·노멀·색 공간이 맞고, 검증 오류 0, in-flight descriptor 수명 문제 없음, 파이프라인 수가 상태 조합 안에서 유지되고 프레임 예산 안 → 4-C로 진행한다.
- 프레임마다 파이프라인을 만든다 → 4-B2의 키·캐시를 먼저 고친다.
- descriptor를 in-flight에서 덮어쓴다 → set 이중화 또는 persistent set으로 고친다.
- 셰이딩이 프레임을 지배한다 → BRDF·광원 수·해상도를 기록하고 범위를 줄인다.
  batching은 아직 하지 않는다.
  4-D에서 draw 비용과 함께 판단한다.

---

## 6. 4-C — 그림자

**목표**: 방향광 시점의 깊이를 한 장의 그림자 맵에 그리고, 본 패스에서 비교 샘플링한다.

**제약**

- 방향광 하나, 그림자 맵 하나.
  CSM·점광·스팟 그림자는 넣지 않는다.
- 광원 투영은 씬 AABB를 덮는 직교 투영으로 시작한다.
  텍셀 스냅으로 카메라가 움직여도 그림자 흔들림을 줄인다.
- 그림자 맵 해상도는 2048에서 시작하고 CLI로 1024/2048/4096을 비교할 수 있게 한다.
- 깊이 전용 패스다.
  색 부착물을 만들지 않는다.
  형식은 [issues/0001](../issues/0001-dzn-d32-sfloat-depth-clear.md)의 dzn 제약을 확인해 정하고, WSLg/dzn에서도 검증한다.
- 비교 샘플러와 3×3 PCF로 시작한다.
  slope-scaled bias와 normal offset을 함께 쓴다.
- 그림자 맵은 처음에는 persistent로 두고 그래프에 import한다.
  transient 전환은 비용을 잰 뒤 결정한다.
- 투명 물체와 per-object `castsShadow` 플래그는 넣지 않는다.
  모든 불투명 물체가 캐스터다.

**순서**: 4-C1 → 4-C2 → 4-C3 → 4-C4

### 4-C1 — 그림자 자원과 광원 행렬 (완료)

- **목표:** 빛 시점의 깊이를 담는 자원과 그 공간을 고정한다.
- **작업 내용:** 깊이 이미지·뷰·비교 샘플러를 만들고, 씬 AABB에서 직교 투영과 near/far를 계산한다.
  광원 행렬을 텍셀 크기에 맞춰 스냅한다.
  샌드박스에 `--shadow on|off`와 `--shadow-size`를 둔다.
- **완료 조건:** 그림자 패스가 깊이를 기록하고, 광원 행렬이 씬 전체를 덮으며, 카메라가 움직여도 그림자가 흔들리지 않고, 검증 오류가 0이다.

### 4-C2 — 샘플링과 바이어스 (완료)

- **목표:** acne와 peter-panning을 허용 범위 안으로 줄인다.
- **작업 내용:** 비교 샘플러와 PCF를 연결하고, slope-scaled depth bias와 normal offset을 적용한다.
  바닥·상자·얇은 판·비스듬한 광원 fixture는 절차적 박스·평면 콘텐츠로 만든다(기존 glTF 데모만으로는 검증할 수 없다).
  샌드박스에 `--shadow-pcf on|off`를 두어 PCF 비용을 비교한다.
  bias 값을 상수로 고정하고 리포트에 남긴다.
- **완료 조건:** fixture에서 acne와 peter-panning이 허용 범위 안이고, shadow on/off 출력 차이가 설명되며, 검증 오류가 0이다.

### 4-C3 — 그래프 통합과 수명 (완료)

- **목표:** 그림자 패스와 본 패스의 순서·배리어·수명을 그래프가 보장한다.
- **작업 내용:** 그림자 패스가 깊이를 쓰고 본 패스가 sampled로 읽도록 선언한다.
  그래프가 두 패스 사이의 배리어를 넣는다.
  리사이즈는 그림자 맵에 영향을 주지 않고, 씬 전환은 광원 행렬만 갱신한다.
- **완료 조건:** 패스 순서가 shadow → main이고, 쓰기 중 샘플링이 없으며, 300프레임 반복 뒤 그림자 자원 메모리가 증가하지 않는다.

### 4-C4 — 품질·비용 측정 (완료)

- **목표:** 그림자 해상도와 PCF가 비용과 품질에 미치는 영향을 기록한다.
- **작업 내용:** shadow off/on, 1024/2048/4096, PCF on/off를 비교한다.
  `shadow gpu`, `gpu frame`, `cpu record`, 그림자 메모리, 시각적 차이를 기록한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 기본 설정이 프레임 예산 안에 있다.
- **측정 결과:** [phase4-c4.md](../benchmarks/phase4/phase4-c4.md) — shadow off/on, 1024/2048/4096, PCF on/off를 3회씩 비교했다.
  기본값은 해상도 2048·PCF on이며, 샌드박스 기본 실행은 4-D2부터 shadow·instancing·multipass를 켠다.
  offscreen은 dzn의 B8G8R8A8Srgb 문제([issues/0002](../issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md))를
  피하도록 RGBA 회피 형식을 쓰고, 인스턴스 슬롯은 첫 프레임 전에 준비한다.
  `shadow gpu` p50 0.061ms, `gpu frame` p50 0.390ms, `cpu record` p50 0.254ms, 그림자 메모리 32MiB로 16.7ms 예산 안이다.
  Debug 검증 레이어 실행에서 검증 오류 0건이다.

**게이트 C — draw 비용을 줄일 것인가**

- 그림자 출력·바이어스·수명이 검증되고, 검증 오류 0, 기본 설정이 예산 안 → 4-D로 진행한다.
- acne·peter-panning이 남는다 → 바이어스와 fixture를 먼저 고친다.
  해상도로 숨기지 않는다.
- 그림자 비용이 크다 → 해상도·PCF·캐스터 범위를 줄인다.
  CSM은 후속 Phase 후보로 기록한다.
- 배리어·수명 오류 → 4-C3를 먼저 고친다.
  batching으로 증상을 가리지 않는다.

---

## 7. 4-D — draw 호출 절감과 기준선

**목표**: 같은 visible 집합을 유지하면서 draw 호출 수를 줄이고, 그 이득을 측정해 Phase 5의 최적화 후보를 정한다.

**제약**

- 배치 키는 **메시 + 재질 + 파이프라인 상태**다.
  재질이 다르면 묶지 않는다.
- 컬링을 먼저 하고, visible 인스턴스만 배치한다.
  배치가 visible 집합을 바꾸지 않는다.
- 인스턴스 데이터는 변환(필요하면 색)을 버퍼로 넘긴다.
  오브젝트마다 push constant를 다시 쓰는 경로를 남기지 않는다.
- 인스턴스 순서는 월드 순서를 유지한다.
  같은 입력에서 draw 순서가 달라지지 않는다.
- 한 배치당 한 번의 instanced draw를 쓴다.
  indirect draw·GPU driven·meshlet은 넣지 않는다.
- CPU 배치 비용을 `cpu record`와 분리해 잔다.
  프레임마다 할당이 늘어나지 않는다.
- RHI의 `draw(vertexCount, instanceCount, firstVertex, firstInstance)` 경로는 이미 있다.
  파이프라인 vertex layout·셰이더·배치 경로를 추가하는 것이 이 단계의 일이다.

**순서**: 4-D1 → 4-D2 → 4-D3 → 4-D4 → 4-D5

### 4-D1 — 배치 계약 (완료)

- **목표:** 무엇을 어떤 순서로 묶을지 고정한다.
- **작업 내용:** `BatchKey`와 `InstanceData`를 정의하고, 첫 등장 순서로 배치를 만들며 배치 안에서는 월드 순서를 유지한다.
  컬링 결과에서 배치를 만드는 경로를 둔다.
  샌드박스에 `--instancing on|off`를 두어 per-object 경로와 같은 빌드에서 비교한다.
- **완료 조건:** 배치 전후 visible 집합이 같고, 같은 입력에서 배치 수·순서가 결정적이며, `batches` · `instances / draw`가 리포트에 남는다.

### 4-D2 — 인스턴스 데이터 업로드 (완료)

- **목표:** 10만 인스턴스를 매 프레임 끊김 없이 넘긴다.
- **작업 내용:** 기준 콘텐츠는 World 공간에서 같은 메시를 대량 배치하는 모드로 둔다 (clip 공간 10만 삼각형 모드와 분리해 잰다).
  인스턴스 버퍼를 만들고 staging 또는 persistent mapped ring으로 갱신한다.
  프레임 슬롯과 제출 완료의 관계를 정해 in-flight 데이터를 덮어쓰지 않는다.
  프레임마다 새 버퍼를 할당하지 않는다.
- **완료 조건:** 10만 인스턴스가 소수 버퍼에 들어가고, 검증 오류·CPU 대기가 없으며, 프레임당 업로드 바이트가 리포트에 남는다.

### 4-D3 — instanced draw 경로 (완료)

- **목표:** 배치 하나를 draw 하나로 그린다.
- **작업 내용:** per-instance vertex attribute 또는 storage buffer 중 하나를 골라 파이프라인과 셰이더에 연결한다.
  vertex attribute를 고르면 RHI vertex layout에 per-instance step rate를 추가한다.
  기존 per-object 경로와 같은 변환·색을 사용한다.
  draw 수를 배치 수로 줄인다.
- **완료 조건:** draw 수가 배치 수와 같고, per-object 경로와 출력이 허용 오차 안에서 일치하며, 검증 오류가 0이다.
- **검증 결과:** per-instance vertex attribute(binding 1, location 3~7) 경로를 사용한다.
  1000 인스턴스 fixture에서 `instancing=on`의 `draws=1`, `batches=1`, `pipelineCreates=0`을 확인했고,
  `instancing=off`와 캡처 해시가 동일했다. clip 공간 단위 삼각형 경로도 캡처 해시가 일치했다.
  Debug 검증 레이어에서 VUID/ERROR 0건이다.

### 4-D4 — 벤치마크와 Phase 5 인계 (완료)

- **목표:** draw 호출 절감의 이득과 한계를 문서로 고정한다.
- **작업 내용:** `docs/benchmarks/phase4/phase4-baseline.md`를 신규 작성한다.
  10만 오브젝트에서 per-object와 instanced를 같은 조건으로 3회 이상 비교하고, 재질·조명·그림자 on/off도 함께 잰다.
  환경·콘텐츠 해시·해상도·present를 기록한다.
  Phase 5 후보(bindless, indirect/GPU driven, async compute, CSM, IBL, 후처리)를 측정 근거와 함께 남긴다.
- **완료 조건:** draw 수·`cpu record`·`cpu submit`·`gpu frame`·p50/p95·메모리 표와 게이트 판정이  문서에 있고, 기존 10만 삼각형 모드의 회귀 결과가 같은 빌드에 있다.
- **측정 결과:** [phase4-baseline.md](../benchmarks/phase4/phase4-baseline.md) — 10만 오브젝트 8조합 × 3회, 재질 1/8 × 조명 on/off, `objects 100000` 회귀를 같은 빌드에서 측정했다.
  instanced 경로는 `draws=98,910 → 1`, `cpu record` 12.643→7.082ms, `gpu frame` 14.378→8.632ms(그림자 off)를 보였다.
  shadow on에서는 그림자 패스가 100,000 draw를 기록해 `cpu record` 18.073ms·`shadow gpu` 11.099ms가 남았고, Phase 5-B indirect/GPU driven을 최우선 후보로 정했다.

### 4-D5 — 유지보수 게이트 (완료)

- **목표:** Phase 4에서 늘어난 패스·재질·그림자·인스턴스 경로의 부채를 닫고 Phase 5로 넘긴다.
- **작업 내용:** ASan/UBSan과 TSan stress를 패스·그래프·인스턴스 경로에 적용한다.
  300프레임 수명 stress에서 transient·descriptor·pipeline·그림자 자원이 기준 상태로 돌아오는지 확인한다.
  파일·함수 크기, 모듈 경계, 벤치마크 회귀 임계값을 점검하고 남은 항목을 부채 등록부에 넣는다.
  장치 손실·OOM 시 자원 정리 정책을 문서화한다.
- **완료 조건:** sanitizer 오류 0, 수명 stress 통과, 프레임 중 파이프라인 생성 0, 기준선 대비 p50/p95 회귀가 임계값 이내, 부채 등록부 갱신.
- **검증 결과:** [phase4-maintenance.md](../benchmarks/phase4/phase4-maintenance.md) — ASan/UBSan default 563/563·stress 45/45, TSan stress 45/45, 300프레임 수명 stress(`pipelineCreations=0`) 통과.
  10만 오브젝트 주요 지표 p50/p95는 기준선 대비 ±10% 이내이고, Phase 3 승계·Phase 4 신규 부채와 장치 손실/OOM 정책을 기록했다.

**Phase 4 완료 정의**

- [x] 패스 그래프가 순환·누락·중복 쓰기를 거부하고, 같은 선언을 같은 순서로 컴파일한다.
- [x] transient 자원과 배리어가 검증 레이어에서 오류 없이 동작하고, 프레임 간 메모리가 증가하지 않는다.
- [x] 2-pass 출력이 직접 그린 경로와 일치한다.
- [x] 스카이박스·그리드·기준면이 depth 관계를 지키며 동작하고, on/off가 화면 해시로 판정된다.
- [x] 재질·노멀·색 공간이 맞고, 재질이 늘어도 프레임 중 파이프라인 생성이 0이다.
- [x] 방향광과 그림자가 동작하고, bias·PCF·해상도 정책이 문서에 있다.
- [x] instancing이 draw 수를 줄이면서 visible 집합과 출력을 유지한다.
- [x] Debug 검증 레이어 VUID/ERROR가 0건이다.
- [x] ASan/UBSan 오류 0, TSan stress 통과, 300프레임 수명 stress 통과
- [x] Release/RelWithDebInfo 기준선과 기존 모드 회귀 결과가 있다.
- [x] Phase 5가 쓸 병목 판정과 지원 제한이 문서에 있다.
- [ ] Phase 7-A가 쓸 편집 가능한 씬·변환 갱신 계약이 문서에 있다.
- [x] 앱 공통 기능이 `apps/common` 라이브러리로 분리돼 있다.

---

## 8. 하지 않는 것

| 항목 | 이유 | 검토 시점 |
|---|---|---|
| bindless · descriptor indexing | 재질 descriptor 수명을 먼저 닫는다 | Phase 5 |
| async compute · 전용 transfer queue | 큐·동기화 복잡도를 먼저 늘리지 않는다 | 병목이 측정될 때 |
| indirect draw · GPU driven · meshlet | CPU 제출 비용을 먼저 재고 비교한다 | Phase 5 |
| CSM · 점광·스팟 그림자 | 방향광 한 장의 품질·비용 기준이 먼저다 | 후속 Phase |
| HDR 큐브맵 · IBL 환경광 · area light | 4-A5의 절차적 스카이박스와 최소 직접광부터 검증한다 | Phase 5-D |
| normal map · emissive · transparency · OIT | 재질·패스 계약을 먼저 고정한다 | 후속 Phase |
| bloom · tonemap · FXAA · TAA | 다중 패스와 그림자 기준선이 먼저다 | Phase 5 이후 |
| transient 메모리 aliasing | 수명·배리어가 맞은 뒤 메모리를 잰다 | 4-A2 이후 |
| scene graph · ECS · 에디터 · 핫 리로드 | Phase 2의 SceneProxy로 충분하다 | Phase 7-A에서 최소 씬 모델만 도입, 전체 ECS·에디터는 별도 |
| ray tracing · variable rate shading | 현재 병목과 무관하다 | 측정 근거가 생길 때 |

---

## 9. 미해결 — 결정 시점

| 질문 | 결정 시점 | 초안의 가정 |
|---|---|---|
| 그래프를 매 프레임 컴파일할 것인가? | 4-A3 | 매 프레임 컴파일, 비용이 보이면 시그니처 캐시 |
| transient 자원을 언제 재사용하나? | 4-A2 | 마지막 읽기 뒤, aliasing 없음 |
| 배리어를 누가 소유하나? | 4-A2 | 그래프가 선언된 usage로만 생성 |
| 재질 descriptor set을 어떻게 나누나? | 4-B2 | 프레임 공통 + 재질별 set, in-flight 이중화 |
| 파이프라인 키에 무엇을 넣나? | 4-B1 | layout·셰이더·부착물 형식·depth/blend |
| 노멀이 없는 메시는? | 4-B1 | flat normal 대체 + 로그 |
| BRDF 범위는? | 4-B3 | Lambert + 최소 GGX, ambient 상수, IBL 없음 |
| 색 공간은 어디서 변환하나? | 4-B1 | sRGB 텍스처 → linear, 출력에서 한 번 |
| 그림자 맵 형식은? | 4-C1 | dzn 제약 확인 후 결정, WSLg에서 검증 |
| 그림자 해상도·bias 기본값은? | 4-C4 | 2048, slope-scaled + normal offset, 3×3 PCF |
| 그림자 맵을 transient로 바꿀 때? | 4-C3 | persistent로 시작, 비용 측정 뒤 |
| 배치 키에 색을 넣나? | 4-D1 | 메시 + 재질 + 파이프라인 상태, 색은 인스턴스 데이터 |
| 인스턴스 데이터 경로는? | 4-D2 | per-instance vertex buffer 먼저, storage는 측정 뒤 |
| indirect를 언제 넣나? | 4-D4 | Phase 4에서는 넣지 않는다 |
| 10만 삼각형 모드를 언제까지 유지하나? | 4-D4 | Phase 5 기준선까지 회귀 비교용으로 유지 |
| 환경 토글은 CLI인가 단축키인가? | 4-A5 | F1 그리드·F2 스카이박스·F3 프리셋 순환·Home 프레이밍·R 복귀 단축키, CLI는 초기값 |

---

## 10. 참고 문서

- [phase3.md](phase3.md) — 3D 카메라·투영·변환·깊이 버퍼 인계 조건, 3-E 조작 UX
- [phase5.md](phase5.md) — GPU 구동 렌더링과 고급 기법 인계 조건
- [phase7.md](phase7.md) — 상호작용·최소 씬 모델·변환 갱신 인계 조건
- [README.md](README.md) — 트랙·유지보수 게이트·외부 라이브러리 정책
- [phase2.md](phase2.md) — AssetManager·SceneProxy·GPU 핸들 인계 조건
- [phase1.md](phase1.md) — 계측·기준선·이벤트·게이트 정책
- [CODING_RULES.md](../CODING_RULES.md) — §9 Ownership, §10 API, §16 성능, §17 동시성, §19 구조
- [phase1-baseline.md](../benchmarks/phase1/phase1-baseline.md) — 10만 오브젝트 기준선과 한계
- [phase1-concurrency.md](../benchmarks/phase1/phase1-concurrency.md) — TSan·스트레스 검증 방법
- [phase1-profiler-overhead.md](../benchmarks/phase1/phase1-profiler-overhead.md) — 계측 ON/OFF 비용
- [issues/0001-dzn-d32-sfloat-depth-clear.md](../issues/0001-dzn-d32-sfloat-depth-clear.md) — dzn 깊이 clear 제약
