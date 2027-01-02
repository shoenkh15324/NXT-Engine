# Phase 6 — 과학 시각화 및 데이터 탐색 환경

> **목표**: 유체·성운·과학 데이터 볼류메트릭 시각화와 **Compute 파이프라인**, **과학 데이터 파이프라인**을 만들고, 그 위에 **Editor 수준의 과학 데이터 탐색 환경**을 구축한다.
> 6-A(Compute)와 6-B(볼류메트릭)는 이미 완료된 핵심 기술 기반이고, 6-C는 데이터 파이프라인과 GUI 연계 계약을 만든다. 데이터셋 탐색·Transfer Function 편집·클리핑·Inspector UI는 [phase7.md](phase7.md)의 7-D(과학 데이터 탐색 환경)로 흡수한다.
> 천문학(N-body·지오데식·floating origin)과 고급 포맷·고급 볼류메트릭은 기본 시뮬레이션 코어(Phase 7) 이후 **[Phase 8](phase8.md)로 분리**한다.

**상태**: 완료. 6-A1~6-A4, 6-B1~6-B4, 6-C1~6-C5가 모두 끝나 게이트 C를 통과했다.
Phase 5 완료(5-D6 게이트 통과)로 6-A 착수 조건이 충족됐고, **6-A1~6-A4와 6-B1~6-B4는 완료**되었다.
**6-C1~6-C5(데이터 파서·볼륨 연결·TF 모델·측정·상태/파라미터 계약)도 완료**되었다. Phase 6은 6-C 게이트 C에서 종료하고, 데이터셋 탐색 UI는 [phase7.md](phase7.md)의 7-D로 흡수한다.
도메인 확장(천문학·FITS/HDF5/DICOM·고급 볼륨)은 Phase 8이다.
이 문서의 6-A·6-B·6-C 항목은 모두 완료된 기능의 계약과 구현 기록이다.

> **번호 참고**: 기존 6-C(천문학 시각화)는 [Phase 8-A](phase8.md)로 옮겼다.
> 6-A → 6-B → 6-C(과학 데이터 파이프라인) 순서로 Phase 6을 마친다.
> 기존 6-D(과학 데이터 탐색 환경)는 Phase 7의 7-D로 흡수했다. 6-C5의 데이터 상태·파라미터 계약은 7-D가 재사용한다.

---

## 목차

- [Phase 6 — 과학 시각화 및 데이터 탐색 환경](#phase-6--과학-시각화-및-데이터-탐색-환경)
  - [목차](#목차)
  - [1. 마일스톤과 게이트](#1-마일스톤과-게이트)
    - [착수 게이트 — Phase 5 인계](#착수-게이트--phase-5-인계)
  - [2. 공통 원칙](#2-공통-원칙)
    - [2.1 과학 데이터 상태·파라미터 계약](#21-과학-데이터-상태파라미터-계약)
    - [2.2 Editor 인계 경계](#22-editor-인계-경계)
    - [계층과 데이터 흐름](#계층과-데이터-흐름)
  - [3. 지표와 판정](#3-지표와-판정)
  - [4. 6-A — Compute 파이프라인](#4-6-a--compute-파이프라인)
    - [6-A1 — 입자·볼륨 갱신 compute 패스 (완료)](#6-a1--입자볼륨-갱신-compute-패스-완료)
    - [6-A2 — 렌더 그래프·큐 동기화 (완료)](#6-a2--렌더-그래프큐-동기화-완료)
    - [6-A3 — 입자 슬롯 상태 체이닝 (완료)](#6-a3--입자-슬롯-상태-체이닝-완료)
    - [6-A4 — Compute 측정 (완료)](#6-a4--compute-측정-완료)
  - [5. 6-B — 볼류메트릭 렌더링](#5-6-b--볼류메트릭-렌더링)
    - [6-B1 — 볼륨 텍스처 계약 (완료)](#6-b1--볼륨-텍스처-계약-완료)
    - [6-B2 — 레이 마칭 패스 (완료)](#6-b2--레이-마칭-패스-완료)
    - [6-B3 — 전송 함수(tf) · 컬러맵 (완료)](#6-b3--전송-함수tf--컬러맵-완료)
    - [6-B4 — 볼류메트릭 측정 (완료)](#6-b4--볼류메트릭-측정-완료)
  - [6. 6-C — 과학 데이터 파이프라인](#6-6-c--과학-데이터-파이프라인)
    - [6-C1 — 데이터 포맷 파서·메타데이터 (완료)](#6-c1--데이터-포맷-파서메타데이터-완료)
    - [6-C2 — 볼륨 데이터 → 볼류메트릭 패스 연결·로딩 상태](#6-c2--볼륨-데이터--볼류메트릭-패스-연결로딩-상태)
    - [6-C3 — 전송 함수(tf)·컬러맵 데이터 모델](#6-c3--전송-함수tf컬러맵-데이터-모델)
    - [6-C4 — 과학 데이터 측정](#6-c4--과학-데이터-측정)
    - [6-C5 — 데이터 상태·파라미터 UI 연계 계약 (완료)](#6-c5--데이터-상태파라미터-ui-연계-계약-완료)
  - [7. 하지 않는 것](#7-하지-않는-것)
  - [8. 미해결 — 결정 시점](#8-미해결--결정-시점)
  - [9. 참고 문서](#9-참고-문서)

---

## 1. 마일스톤과 게이트

| 마일스톤 | 답하려는 질문 | 산출물 |
|---|---|---|
| **6-A Compute 파이프라인 (완료)** | GPU 컴퓨트로 입자·볼륨 데이터를 병렬로 갱신할 수 있나? | 5-C3 compute 인프라 재사용, 입자·볼륨 갱신 패스, 측정 |
| **6-B 볼류메트릭 렌더링 (완료)** | 표면이 아닌 부피(유체, 성운, 강착 원반)를 시각화할 수 있나? | 레이 마칭, 볼류메트릭 텍스처, 전송 함수(tf), 컬러맵 |
| **6-C 과학 데이터 파이프라인** | raw 3D·CSV 데이터를 읽고, GUI가 연결할 수 있는 메타데이터·상태·파라미터 계약을 제공할 수 있나? | 데이터 파서·메타데이터, 볼륨 업로드·로딩 상태, TF/컬러맵 모델, 데이터 측정, UI 연계 계약 |

```text
Phase 5 인계 → 6-A(완료) → [게이트 A] → 6-B(완료) → [게이트 B] → 6-C → [게이트 C] → Phase 7
                                                                      (7-D로 과학 데이터 탐색 흡수)
```

정확성·수치 검증 게이트를 통과하지 못하면 다음 단계로 넘어가지 않는다.
성능 미달은 측정 구간과 원인을 기록하고, 해당 단계의 범위를 줄여 다시 검증한다.

### 착수 게이트 — Phase 5 인계

- Phase 5의 렌더 그래프 · 재질 · 그림자 · 인스턴싱 계약이 닫혀 있어야 한다.
- Phase 5 기준선(per-object vs instanced, 그림자 해상도·bias, bindless·간접·IBL·후처리·compute 비용)을 같은 빌드·환경에서 다시 잴 수 있어야 한다.
  IBL·후처리 기준선은 [phase5-d5.md](../benchmarks/phase5/phase5-d5.md), 유지보수 게이트는 [phase5-d6.md](../benchmarks/phase5/phase5-d6.md)에 있다.
- `src/nxt/renderer/graph/render_graph.hpp`, `src/nxt/renderer/passes/render_pass.hpp`, `src/nxt/renderer/passes/postprocess/compute_pass.hpp`, `src/nxt/renderer/compute/compute_queue.hpp`, `src/nxt/assets/types/cpu_material.hpp`(`MaterialDesc`), `src/nxt/engine/scene/material_snapshot.hpp`, `src/nxt/renderer/descriptor/material_set.hpp`가 Phase 5까지의 계약대로 구현되어 있어야 한다.
- 과학 시각화는 Compute와 볼류메트릭을 전제로 하므로, Phase 5가 끝나지 않았다면 6-A만 먼저 만들지 않는다.
- 데이터셋 탐색·TF 편집·과학 Inspector·클리핑·프로브 UI는 [phase7.md](phase7.md)의 7-D로 흡수했다.
  Phase 6은 6-C 데이터 파이프라인과 UI 중립 계약까지 닫고 Phase 7로 넘긴다.
- 천문학·N-body·floating origin·타임 워프는 고정 스텝·단위·정밀도·상태 해시 계약(7-B)이 먼저이므로 [Phase 8](phase8.md)로 넘긴다.
  FITS·HDF5·DICOM과 고급 볼류메트릭(동적·멀티 해상도·marching cubes)도 Phase 8이다.

---

## 2. 공통 원칙

| 원칙 | 계약 |
|---|---|
| **과학적 정확성 우선** | 시각적 아름다움보다 수치적 정확성이 우선이다. 볼륨·데이터 변환은 단위 테스트와 기준 fixture로 검증한다 |
| **Compute는 그래프와 큐로 제출** | GPU 컴퓨트 갱신 패스는 RenderGraph의 `Compute` 도메인과 `ComputeQueue`(전용 compute 큐 또는 그래픽스 큐 폴백)로 제출하고, 그래픽스 제출과 semaphore·fence로 동기화한다. CPU Job System은 컬링·로딩 등 CPU 작업에 그대로 쓴다 |
| **볼류메트릭은 표면 렌더링과 분리** | 볼류메트릭 패스는 기존 삼각형/메시 패스와 별도의 패스로 구현한다. 패스 그래프에서 순서와 배리어를 명시한다 |
| **고정밀 좌표** | 도메인 확장(8-A)에서 천문 단위 거리를 다룰 때는 7-B0의 double·float32 경계와 floating origin 규약을 따른다 |
| **시각화는 데이터 중심으로** | 과학 데이터(raw 3D·CSV, Phase 8의 FITS·HDF5·DICOM 등)는 별도 파서로 읽고, 렌더러는 가공된 볼륨/입자 데이터를 소비한다 |
| **데이터 계층은 UI를 모른다** | 6-C는 데이터·상태·오류·파라미터를 중립 계약으로 제공하고, Editor UI·위젯·외부 UI 타입에 의존하지 않는다 |
| **측정 후 최적화** | 볼류메트릭 해상도·LOD·스트리밍은 측정 후에만 도입한다 |
| **정확성 먼저** | 수치 변환은 단위 테스트와 해석적 해(해석적 솔루션)와 비교해 검증한다. 성능 판정은 Release/RelWithDebInfo에서 한다 |
| **기존 경로 유지** | 10만 삼각형 · Phase 2~5 렌더링 경로와 `--data on|off`, `--ui on|off`, 헤드리스 경로를 같은 빌드에서 전환·비교할 수 있게 둔다 |

### 2.1 과학 데이터 상태·파라미터 계약

6-C는 데이터를 읽고 GPU에 올리는 데서 끝나지 않고, 7-D와 Phase 8이 GUI에서 다룰 수 있는 **중립 상태·파라미터 계약**을 제공한다.

**데이터셋 서술·상태**

| 계약 | 내용 |
|---|---|
| `DatasetId` / 세대(generation) | 요청·교체·취소를 구분하는 안정적 식별자. 늦게 도착한 완료를 폐기하는 데 쓴다 |
| `DatasetMetadata` | 원본 경로, 포맷, 차원(예: 3D 해상도), 스칼라 타입, 채널, 최소·최대·유효 범위, 복셀 간격, 물리 단위, 좌표계·축 방향, 권장 TF/컬러맵, 파일 크기·버전/해시 |
| `DatasetState` | `Idle → Queued → Loading(parse) → Uploading → Ready`, 또는 `Failed`/`Cancelled`. 단계, 진행률(알 수 있으면), 읽은/올린 바이트, 구조적 오류를 포함 |
| `DatasetError` | 코드(파일 없음·파싱 실패·미지원 포맷·차원 불일치·업로드 실패·취소·메모리 초과), 단계, 메시지 키, 복구 가능 여부 |
| 교체 의미 | 새 데이터셋이 `Ready`가 되기 전까지 이전 데이터셋을 계속 렌더한다. 취소·stale 완료는 자원을 남기지 않는다 |
| `DatasetService` (가칭) | 메인 스레드에서 요청·교체·취소·상태 스냅숏 읽기를 제공. UI·렌더러 타입을 모른다 |
| `DataParameter` | 정규화 범위, TF/컬러맵 참조, 클리핑, density scale, 샘플링/품질 설정의 값·범위·적용 분류·직렬화 키. 7-A7 Property 어댑터가 Editor 서술로 변환한다 |

**과학 데이터 파라미터 적용 분류 (7-A §2.4 분류 재사용)**

| 파라미터 | 분류 | 적용 시점·동작 |
|---|---|---|
| 데이터셋 선택·교체·포맷 | Rebuild(비동기 교체) | worker 파싱→예산 업로드→`Ready`에서 원자적 교체. 이전 데이터 유지, 진행률·취소·오류 표시 |
| 정규화 범위·클램프 | Live | 다음 프레임 값 매핑/TF 입력에 반영 |
| Transfer Function 제어점·컬러맵 | Live(예산 분할 가능) | 1D LUT 재생성·업로드를 프레임 예산 안에서 반영 |
| Volume 해상도·볼륨 크기 | Rebuild | 볼륨/관련 descriptor·뷰 재생성. 프레임 중 파이프라인 생성 금지 |
| Ray Marching Step Count·최대 거리·Density Scale·흡수/산란 | Live | 유니폼/상수 갱신, 다음 프레임 반영(스텝 수는 합리적 범위로 클램프) |
| 클리핑 평면/박스 | Live | 다음 프레임 셰이더 파라미터·기즈모 동기화 |
| 좌표축·단위 표시·데이터 축 방향 | Live | 표시 변환·축 안내 갱신. 데이터 재업로드가 필요하면 Rebuild로 승격 |
| 샘플링·시각화 품질(볼륨 품질) | Live 또는 Rebuild | 파이프라인/리소스 변경 여부를 속성 서술에 명시 |
| 데이터 축·좌표계의 물리적 재매핑 | Rebuild 또는 SimRestart | 데이터 의미·시뮬레이션 좌표가 바뀌면 재업로드·재시작 정책을 따른다 |
| 로딩 worker 수·업로드 예산 | ProcessRestart | 시작 시 고정 설정. Inspector에는 읽기 전용/재시작 필요로 표시 |

- 진행률·오류·상태는 로그·CLI 리포트·헤드리스에서도 같은 코드와 의미로 보인다.
- 데이터셋 교체 중에도 Viewport·시뮬레이션·UI 이벤트 루프가 멈추지 않는다.
- 같은 데이터·같은 TF·같은 파라미터가 준비 완료 뒤 같은 LUT·화면 해시를 낸다.

### 계층과 데이터 흐름

```text
과학 데이터(raw 3D·CSV · Phase 8: FITS·HDF5·DICOM)
   ↓ 데이터 파서 (worker) + 메타데이터·상태·오류
CPU 볼륨/입자 데이터
   ↓ Compute 패스 (RenderGraph Compute 도메인 · ComputeQueue) / 업로드 예산
GPU 볼륨 텍스처 · 입자 버퍼
   ↓
렌더 그래프 (볼류메트릭 패스 · 메시 패스 · 후처리 · UI 패스)
   ↓
화면

Editor UI (7-A 셸·Inspector·7-D Dataset Browser)
   ↓ PropertyChange / EditorCommand (7-A7/A8)
데이터·시각화 설정 상태 (6-C 중립 계약)
   ↓
자원 갱신 / 렌더 파라미터
   ↓
Viewport
```

`renderer`는 `vk::`를 모르고, 그래프는 특정 백엔드를 모른다.
과학 데이터는 `engine`이 아니라 별도 데이터 계층에서 파싱해 렌더러에 전달한다.
UI는 데이터 계층·렌더러 내부를 직접 호출하지 않고 Property/Command 계약을 거친다.

---

## 3. 지표와 판정

| 지표 | 정의 |
|---|---|
| `compute ms` | GPU 컴퓨트 패스의 실행 시간. 기존 Phase 5 로그/JSON의 `compute`·`computeCpu`·`queueWait`·`computeDispatches`·`computeQueueActive` 필드를 재사용한다 |
| `particle count` | 시뮬레이션 중인 입자 수 |
| `volumetric ms` | 볼류메트릭 레이 마칭 패스의 GPU 시간 |
| `ray march steps` | 레이 마칭 한 광선당 보행 스텝 수 |
| `transfer function` | 사용 중인 전송 함수(tf)의 이름/파라미터 |
| `dataset ready` | 데이터 요청 → `Ready`까지의 시간(파싱·업로드 단계 분리 가능) |
| `dataset upload ms` | CPU→GPU 볼륨 업로드 시간과 바이트 |
| `load progress/error` | 로딩 단계·진행률·오류 코드가 UI/로그/리포트에서 일치하는지 확인 |
| `data probe` | Viewport 프로브 클릭 → 데이터 값·좌표·tf 매핑 결과 확정까지의 시간 |
| `tf upload` | TF 제어점/컬러맵 변경 → LUT 텍스처 반영까지의 시간 |
| `data param apply` | 데이터·시각화 PropertyChange → 엔진 상태/렌더 반영까지의 시간 |
| `gpu frame` | timestamp start → end (Phase 1과 같은 정의) |
| `cpu frame` | 프레임 시작 → submit 반환 |
| `draw calls` | 제출한 draw 수 (visible / total) |
| `memory` | 볼륨 텍스처·입자 버퍼·과학 데이터·UI/아틀라스별 현재/최대 바이트 |

> `n-body ms`, `energy conservation`, `orbit error`, `floating origin` 지표는 [Phase 8-A](phase8.md)로 옮겼다.
> Phase 6는 Compute·볼륨·데이터 경로 비용만 잰다. GUI 탐색 비용은 Phase 7의 7-D·7-E에서 잰다.

- 프레임 지표는 워밍업 60프레임을 제외하고 중앙값·p95로 기록한다.
- 수치 시뮬레이션은 단위 테스트와 해석적 해 비교를 병행한다.
- 볼류메트릭 렌더링은 레이 마칭 스텝 수와 이미지 품질을 함께 기록한다.
- 데이터 지표는 데이터 크기·포맷·차원·볼륨 해상도·TF·업로드 예산을 함께 기록한다.
- GUI 탐색 지표는 데이터 크기와 무관하게 요청 반환·UI 반응이 막히지 않는지 함께 기록한다.
- 성능 판정은 Release/RelWithDebInfo에서 한다.
  Debug + 검증 레이어는 정확성 검증에 쓴다.
- 해상도, present 방식, 볼륨 해상도, 입자 수, 데이터 포맷, CPU/GPU/드라이버/컴파일러, UI 라이브러리/버전을 결과와 함께 기록한다.

---

## 4. 6-A — Compute 파이프라인

**목표**: GPU 컴퓨트로 입자·유체·볼륨 데이터를 병렬로 갱신하고, 5-C3의 compute 인프라 위에서 프레임 경계 동기화와 측정을 연결한다.

**제약**

- RHI compute pipeline(`createComputePipeline`), compute encoder(`setComputePipeline`/`dispatch`), `RenderGraph`의 `PassDomain::Compute`, `ComputeQueue`(`--async-compute on|off`, 전용 compute 큐 또는 그래픽스 큐 폴백)는 **5-C3에서 이미 구현됐다**.
  6-A는 이 프레임워크를 재사용하고, 입자·볼륨 갱신용 compute 버퍼·셰이더·패스 계약만 추가한다.
  새 compute 큐·파이프라인 추상화를 만들지 않는다.
- `--async-compute`의 기본값은 기존처럼 `off`(그래픽스 큐)로 두고, 입자·볼륨 갱신 비용을 측정해 기본값을 정한다.
- Phase 5 GPU-driven 경로의 성능 부채(5-C5 GPU 컬링·5-C6 슬롯 메모리)는 Phase 5에서 해소됐고 6-A 범위가 아니다.
- 컴퓨트 갱신 패스는 `RenderGraph` compute 도메인에 선언하고 `ComputeQueue`로 제출하며, 그래픽스 제출과 semaphore·fence로 동기화한다.
- 컴퓨트 결과(입자 위치, 볼륨 밀도)는 그래픽스 패스에서 소비한다.
- 기존 그래픽스 패스와 컴퓨트 패스의 배리어(`StorageWrite → Sampled`/`StorageRead`)·세마포어 동기화를 명시한다.
- N-body 중력·유체 솔버 같은 **도메인 시뮬레이션 자체**는 이 단계에서 구현하지 않는다.
  기본 시간·상태 계약(7-B) 이후 [Phase 8](phase8.md)에서 다룬다.
- `--compute on|off`로 같은 빌드에서 비교한다.

**순서**: 6-A1 → 6-A2 → 6-A3 → 6-A4 (완료)

### 6-A1 — 입자·볼륨 갱신 compute 패스 (완료)

- **목표:** 5-C3의 compute 패스 인프라를 재사용해 입자·볼륨 데이터 갱신 패스의 계약을 정의한다.
- **작업 내용:** 입자 위치·속도 storage buffer와 볼륨 밀도 storage image/texture를 정의하고, 갱신 compute 셰이더의 workgroup 크기·invocation 수·입출력 바인딩을 `ComputePass` 방식으로 계약한다.
  `PassDomain::Compute` 패스로 선언해 그래프가 `StorageRead`/`StorageWrite` 배리어를 계획하게 한다.
- **완료 조건:** 입자·볼륨 갱신 패스가 결정적이고, 검증 레이어 오류 0이며, `computeDispatches`에 dispatch 수가 기록된다.

### 6-A2 — 렌더 그래프·큐 동기화 (완료)

- **목표:** 컴퓨트 갱신 결과를 그래픽스 렌더 패스와 프레임 경계에서 동기화한다.
- **작업 내용:** `RenderGraph`의 compute→graphics 배리어와 `ComputeQueue` 제출(`computeWaitSemaphore`)을 재사용하고, in-flight 프레임 슬롯을 이중화해 프레임 N+1 갱신을 프레임 N 그래픽스와 겹칠 수 있게 한다.
  CPU Job System은 입자 초기화·데이터 준비 같은 CPU 작업에만 쓴다.
- **완료 조건:** 컴퓨트 결과가 같은 프레임(또는 다음 프레임 슬롯) 그래픽스 패스에 반영되고, `compute`·`computeCpu`·`queueWait` 지표를 기록한다.
  검증 오류 0.

### 6-A3 — 입자 슬롯 상태 체이닝 (완료)

- **목표:** 슬롯 사이에 입자 상태를 이어 붙여 프레임마다 한 스텝씩 부드럽게 움직이게 한다.
- **작업 내용:** 이전 프레임 슬롯의 입자 위치·속도를 현재 슬롯 갱신이 읽어 이어받도록 storage buffer 바인딩과 descriptor를 확장하고, compute→compute 배리어와 이전 프레임 완료 동기화를 명시한다.
  in-flight 슬롯 이중화는 유지해 프레임 N+1 갱신이 프레임 N 그래픽스 소비와 겹칠 수 있게 둔다.
- **완료 조건:** 같은 프레임 소비 패스가 방금 갱신된 슬롯을 그리며 입자가 매 프레임 한 스텝씩 움직이고, 같은 프레임 캡처가 결정적이며, 검증 오류 0이다.

### 6-A4 — Compute 측정 (완료)

- **목표:** 컴퓨트 작업이 프레임에 미치는 영향을 분리한다.
- **작업 내용:** `--compute on|off`, 입자 수 스윕을 잰다.
  `compute`, `computeCpu`, `queueWait`, `computeDispatches`, `computeQueueActive`, `cpu frame`, `gpu frame`, `memory`를 기록한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 컴퓨트가 그래픽스 프레임을 block하지 않으며, 300프레임 뒤 메모리 증가가 없다.
- **구현:** `--particles N` 옵션과 런타임 입자 수(`RendererFeatureDesc::particleCount`·`ParticleVolumePass::capacity`)를 추가하고 `particleBytes`·`ResourceSnapshot::particleMemoryBytes`를 로그·JSON·stress에 연결했다. [phase6-a4.md](../benchmarks/phase6/phase6-a4.md)에 RelWithDebInfo 30/60 `--compute on/off`·`--async-compute on/off`·입자 수 스윕(256~65536) 표, Debug 90/300 검증 오류 0, 300프레임 frame-lifetime stress(`baselineRestored=true`, 입자 1,572,864B 고정)를 기록했다. 기본값은 `compute=on`, `asyncCompute=off`, `particleCount=1024`로 정했다(기본 1024입자 compute GPU 0.008ms·queueWait 0.002ms).

**게이트 A — 볼류메트릭을 넣을 것인가**

- 6-A 갱신 패스·상태 체이닝·렌더 그래프/큐 동기화·측정이 검증되고, 검증 오류 0, 컴퓨트 비용이 문서에 → 6-B로 진행한다.
- 컴퓨트가 그래픽스를 block한다 → 배리어·세마포어 설계를 먼저 고친다.
- 컴퓨트 결과가 결정적이지 않다 → 디스패치 크기·버퍼 초기화·부동소수 순서를 먼저 고친다.

---

## 5. 6-B — 볼류메트릭 렌더링

**목표**: 표면이 아닌 부피(유체, 성운, 강착 원반)를 레이 마칭으로 시각화한다.

**제약**

- 첫 구현은 **정적 볼륨 텍스처 하나**를 레이 마칭으로 렌더링한다.
  동적 볼륨 업데이트는 [Phase 8-B](phase8.md)에서 6-A의 컴퓨트 결과와 연동한다.
- 전송 함수(tf)로 밀도·색을 매핑하고, 컬러맵(colormap)을 적용한다.
- 레이 마칭 스텝 수·최대 보행 거리를 파라미터로 두고, 품질과 성능을 트레이드오프한다.
- 기존 삼각형/메시 패스와 별도의 볼류메트릭 패스로 구현한다.
  패스 그래프에서 순서를 명시한다.
- `--volumetric on|off`, `--ray-march-steps N`로 같은 빌드에서 비교한다.

**순서**: 6-B1 → 6-B2 → 6-B3 → 6-B4 (완료)

### 6-B1 — 볼륨 텍스처 계약 (완료)

- **목표:** 볼륨 텍스처의 생성·샘플링·수명을 고정한다.
- **작업 내용:** 3D 텍스처(또는 텍스처 배열)를 만들고, 밀도·색 채널을 정의한다.
  샘플러·필터링 모드·래핑 모드를 정한다.
- **완료 조건:** 볼륨 텍스처가 올바르게 샘플링되고, 검증 오류가 0이다.

### 6-B2 — 레이 마칭 패스 (완료)

- **목표:** 카메라 광선을 볼륨 텍스처를 따라 보행하며 누적 색·밀도를 계산한다.
- **작업 내용:** 레이 마칭 셰이더를 만들고, 전송 함수(tf)로 밀도→색·투명도를 매핑한다.
  앞면·뒷면 보행·조기 종료(early termination)를 구현한다.
- **완료 조건:** 볼륨이 화면에 보이고, 전송 함수 변경에 따라 색이 변하며, 검증 오류가 0이다.

### 6-B3 — 전송 함수(tf) · 컬러맵 (완료)

- **목표:** 볼륨 밀도를 시각적 색·투명도로 매핑한다.
- **작업 내용:** 1D 전송 함수(tf)를 만들고, 컬러맵(예: 파랑→빨강, 흑체 복사 등)을 적용한다.
  tf를 실시간으로 변경할 수 있게 한다.
- **완료 조건:** tf 변경이 볼륨 외관에 즉시 반영되고, 컬러맵이 과학 데이터 해석에 적합하다.

### 6-B4 — 볼류메트릭 측정 (완료)

- **목표:** 레이 마칭 스텝 수·볼륨 해상도가 비용과 품질에 미치는 영향을 분리한다.
- **작업 내용:** `--volumetric on|off`, 스텝 수 스윕, 볼륨 해상도 스윕을 잰다.
  `volumetric ms`, `ray march steps`, `gpu frame`, `memory`를 기록한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 기본 설정이 프레임 예산 안에 있다.
- **구현:** 레이 마칭 패스 timestamp(`volumetricGpu` 타임스탬프 구간 8/9, `FrameSummary::volumetricGpuMs`)를 추가하고, `--volume-size N` 옵션과 런타임 볼륨 해상도(`VolumeTexture` 해상도 인자·`RendererFeatureDesc::volumeSize`)를 연결했다. 벤치마크 설정·로그·JSON에 `volumetric`·`rayMarchSteps`·`volumeSize`·`transfer`·`volumeMemoryBytes`·`volumetricGpu`·`volumeBytes`를 기록하고 `ResourceSnapshot::volumeMemoryBytes`를 stress에 연결했다. [phase6-b4.md](../benchmarks/phase6/phase6-b4.md)에 RelWithDebInfo 30/60 `--volumetric on/off`·스텝 수 스윕(8~256)·볼륨 해상도 스윕(16³~128³) 표, Debug 90/300 검증 오류 0, 300프레임 frame-lifetime stress(`baselineRestored=true`, `volume=540672B` 고정)를 기록했다. 기본값은 `volumetric=on`, `rayMarchSteps=64`, `volumeSize=32`, `tf=blue-red`로 정했다(기본 GPU 프레임 p50 1.400ms, `volumetricGpu` 0.941ms로 16.67ms 예산 안이며, 비용은 스텝 수에 선형·해상도는 메모리에만 영향을 준다).

**게이트 B — 과학 데이터 파이프라인을 넣을 것인가**

- 볼류메트릭 패스·tf·측정이 검증되고, 검증 오류 0, 볼류메트릭 비용이 문서에 → 6-C로 진행한다.
- 레이 마칭이 프레임을 지배한다 → 스텝 수·해상도를 줄이거나 조기 종료를 최적화한다.
- 볼륨 품질이 낮으면 → tf·샘플링·필터링을 먼저 고친다.
- 동적 볼륨 업데이트·멀티 해상도·marching cubes는 요구가 확인되면 [Phase 8](phase8.md)에서 다룬다.

---

## 6. 6-C — 과학 데이터 파이프라인

**목표**: raw 3D 배열·CSV 같은 기본 과학 데이터를 읽어 볼류메트릭·입자 시각화에 연결하고, GUI(7-D)와 Phase 8 포맷 어댑터가 사용할 메타데이터·로딩 상태·오류·파라미터 계약을 제공한다.

**제약**

- 첫 구현은 **간단한 볼륨 데이터(raw 3D 배열 또는 CSV)**를 읽어 볼류메트릭 패스에 연결하는 수준이다.
  FITS·HDF5·DICOM 같은 도메인 포맷은 [Phase 8](phase8.md)로 넘긴다.
- 데이터 파일 읽기·파싱은 로딩 worker에서 수행하고, GPU 볼륨 업로드는 `AssetLoader::pump()`(`Engine::pumpFrame()`에서 호출)의 프레임 예산 안에서 수행한다.
  메인 스레드는 대용량 데이터 로딩을 기다리지 않는다.
- 전송 함수(tf) 데이터 모델로 과학 데이터 값을 색·투명도에 매핑한다.
  6-C3은 **데이터 모델·프리셋·LUT 생성 계약**까지이고, TF 제어점 UI 편집기는 7-D2다.
- 멀티 해상도 볼륨(mipmap-like)은 [Phase 8](phase8.md)로 넘기고, 첫 구현은 단일 해상도로 시작한다.
- UI·위젯·외부 UI 타입에 의존하지 않는다. GUI 연계는 중립 상태·파라미터 계약과 6-C5로 정의한다.
- `--data on|off`, `--data-path <경로>`로 같은 빌드에서 비교한다. 헤드리스도 같은 경로를 쓴다.

**순서**: 6-C1 (완료) → 6-C2 (완료) → 6-C3 (완료) → 6-C4 (완료) → 6-C5 (완료)

### 6-C1 — 데이터 포맷 파서·메타데이터 (완료)

- **목표:** 과학 데이터 포맷을 읽어 CPU 볼륨/입자 데이터와 메타데이터로 변환한다.
- **작업 내용:** 최소한의 데이터 포맷(raw 3D, CSV)을 파싱하는 모듈을 만든다.
  파일 읽기·파싱은 2-A/2-B의 비동기 로딩 경로와 같은 worker·완료 이벤트·`AssetLoader::pump()` 소비 구조로 연결한다.
  `DatasetMetadata`(차원, 스칼라 타입, 채널, 범위, 복셀 간격, 단위, 축·좌표계, 파일 크기·해시)를 산출하고,
  파싱 실패·미지원 포맷·차원 불일치·범위 이상을 구조적 오류로 반환한다.
  FITS·HDF5·DICOM 같은 도메인 포맷은 [Phase 8](phase8.md)에서 다룬다.
- **완료 조건:** 테스트 데이터 파일을 읽어 볼륨 데이터·메타데이터로 변환하고,
  잘못된 파일이 명시적 `DatasetError`로 끝나며, 검증 오류가 0이고,
  메인 스레드가 파일 크기에 비례해 멈추지 않으며, 메타데이터가 동일 입력에 결정적이다.
- **구현:** `src/nxt/assets/dataset/dataset_contract.hpp`·`dataset_parser.hpp/.cpp`에 텍스트 헤더 + raw3/CSV 파서, `DatasetMetadata`·`DatasetError`·`DatasetLimits` 계약을 추가하고 `CpuDataset`을 `AssetManager`·`AsyncAssetLoader`의 worker/완료 이벤트/`AssetLoader::pump()` 경로에 연결했다(요청은 App 소유·세대 0, unload 후 완료는 stale 폐기). `Engine::requestDataset()`·`AssetLoader::pump()`·`--data on|off`/`--data-path PATH` CLI와 벤치마크 로그·JSON(`datasetCompleted`/`datasetFailed`, `data`/`dataPath`)을 연결했으며, `datasetFailed > 0`이면 리포트 상태가 `asset-failed`가 된다. 계약·fixture 안내는 [dataset-contract.md](../assets/dataset-contract.md), fixture 17종과 해시는 `tests/fixtures/dataset/`, 테스트는 `tests/nxt/assets/dataset/`·`loading/async_dataset_loader_test.cpp`에 있다.

### 6-C2 — 볼륨 데이터 → 볼류메트릭 패스 연결·로딩 상태 (완료)

- **목표:** CPU에서 읽은 볼륨 데이터를 GPU 볼륨 텍스처로 업로드하고, 교체·진행률·취소·오류 상태를 제공한다.
- **작업 내용:** 6-B의 볼륨 텍스처에 데이터를 업로드하고, 전송 함수(tf)로 과학 데이터 값을 색·투명도에 매핑한다.
  업로드는 `AssetLoader::pump()`의 프레임 예산 안에서 수행한다.
  `DatasetService`의 `DatasetState`(Queued/Loading/Uploading/Ready/Failed/Cancelled), 세대 관리, 교체 시 이전 데이터 유지,
  준비 전 대체 값, 취소·stale 완료 폐기를 구현한다.
  진행률(알 수 있으면)·읽은/올린 바이트·오류 코드를 로그와 리포트에 남긴다.
- **완료 조건:** 외부 데이터 파일이 볼류메트릭 패스에 반영되고, tf 변경에 따라 외관이 바뀌며,
  업로드 중에도 프레임이 진행되고, 취소·교체가 자원 누수 없이 이전/새 데이터를 일관되게 유지하며,
  실패가 구조적 오류로 남고 검증 오류가 0이다.
- **구현:** `dataset_contract.hpp`에 `DatasetState`·`DatasetStatus`·`DatasetId`/`DatasetGeneration`, `UploadFailed`/`Cancelled` 오류 코드와 `Upload` 단계를 추가하고, 중립 상태 기계 `DatasetService`(`src/nxt/assets/dataset/dataset_service.*`)와 스칼라 정규화·정육면체 리샘플 매핑(`dataset_volume_mapping.*`, `valueMin/valueMax` 정규화·상수 범위 0.5·R=밀도/GBA=회색)을 만들었다. `VolumeTexture`·`Renderer`는 스테이징 버퍼에 프레임 예산 슬라이스로 데이터를 받고 완료 시 새 3D 이미지를 복사·샘플링 검증한 뒤 `device.waitIdle()` 후 활성 이미지·뷰를 원자적으로 교체하며 `VolumetricRayMarchPass` descriptor를 재바인딩한다(검증 불일치·취소 시 새 자원만 정리하고 이전 볼륨 유지). `AssetLoader::requestDataset()`이 `DatasetId`를 반환하고 `pumpDatasets()`가 `AssetLoader::pump()` 예산 안에서 매핑·업로드·진행률 갱신·취소/교체/stale 폐기·CPU 해제를 수행하며, 준비 전에는 초기 절차적 볼륨이 대체 값으로 유지된다. `Engine::datasetStatus()`·`cancelDataset()`과 `--data` 경로 로그·벤치마크 `benchmark: dataset` 줄·JSON `dataset` 객체(`state`/`error`/`stage`/`progress`/`readBytes`/`uploadedBytes`) 및 `datasetUploads`/`datasetUploadBytes` 자산 총계를 연결했고, 계약·상태·매핑·리포트 테스트를 추가했다. 계약 상세는 [dataset-contract.md](../assets/dataset-contract.md) §7에 있다.

### 6-C3 — 전송 함수(tf)·컬러맵 데이터 모델 (완료)

- **목표:** 과학 데이터 값을 색·투명도로 매핑하는 전송 함수(tf)의 데이터 모델·프리셋·결정적 LUT 생성을 제공한다.
- **작업 내용:** 확률값 범위·정규화·클램프, 제어점 목록, 컬러맵(예: 파랑→빨강, 흑체 복사 등), 1D LUT 해상도를 가진 TF 모델을 만든다.
  미리 정의된 tf(뼈·연조직·공기 등)와 컬러맵 프리셋을 제공한다.
  LUT 생성·업로드를 프레임 예산 안에서 수행하고, 모델·프리셋의 직렬화 키와 해시를 정의한다.
  **tf 제어점 UI 편집기는 7-D2다.**
- **완료 조건:** 같은 데이터·같은 tf 모델/프리셋이 같은 LUT·화면 해시를 내고,
  tf 변경이 다음 프레임(또는 예산 분할 완료 프레임)에 반영되며,
  잘못된 제어점·범위가 검증 오류로 거부되고, 프리셋 직렬화 왕복이 일치한다.
- **구현:** `transfer_function_model.hpp/.cpp`에 `TransferFunctionModel`(정규화 범위·LUT 해상도 16..1024·컬러맵·제어점 목록·texel 색 모드), `ColormapPreset`(blue-red·blackbody·grayscale·viridis), `TransferFunctionPreset`(기존 4 + bone·soft-tissue·air), `validateTransferFunctionModel` 검증 오류 코드, 정규화/클램프, 결정적 LUT 생성(`generateTransferFunctionLut`·예산 슬라이스용 `generateTransferFunctionLutRange`), FNV-1a 64 LUT/모델 해시, 정규 직렬화(`nxt-tf 1`)·파싱 왕복, 프리셋 키(`nxt.tf.*`)를 추가했다. `VolumeTransferFunction`은 256×1 RGBA32F 활성 LUT와 스테이징 예산 업로드를 소유하고 `Renderer::begin/append/cancelTransferFunctionUpload`로 프레임 예산 안에서 교체하며, `Engine::setTransferFunction`·`setTransferFunctionPreset`·`pumpTransferFunctionUpload`가 검증·교체 취소·완료 프레임 원자적 모델 교체를 담당한다. `--tf`가 새 프리셋을 받고 `--tf-upload-bytes`(기본 4096B = 한 프레임, 16B 이상)로 분할을 조절하며, 벤치마크 `benchmark: transfer function` 줄·JSON `transferFunction` 객체에 키·해시·LUT 해상도·컬러맵·업로드 상태를 기록한다. 모델·LUT·직렬화 계약 테스트는 `tests/nxt/renderer/passes/volumetric/transfer_function_model_test.cpp`에 있다.

### 6-C4 — 과학 데이터 측정 (완료)

- **목표:** 데이터 크기·볼륨 해상도·로딩 예산이 비용에 미치는 영향을 잰다.
- **작업 내용:** 데이터 크기 스윕, 볼륨 해상도 스윕을 잰다.
  `request latency`, `dataset ready`, `upload CPU/GPU`, `dataset upload ms`, `volumetric ms`, `memory`, `gpu frame`, `upload deferred/dropped`를 기록한다.
  데이터 크기·포맷·업로드 예산을 함께 기록하고, GUI 반응성(요청 반환·프레임 진행)을 확인한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 대용량 데이터도 메모리 상한 안에서 동작하며,
  요청 반환 지연이 데이터 크기와 무관하고, 로딩 중 프레임 정지가 없으며, 300프레임 뒤 자원이 기준 상태로 돌아온다.
- **구현:** `AssetLoader::DatasetTiming`으로 `requestLatency`·`requestToCpuReady`·`dataset ready`·`dataset upload`·`upload CPU/GPU`·`uploadFrames`를 계측하고 `AssetTotals::datasetUploadDeferred`, `peakDatasetCpuBytes`(CpuReady 고수위), `peakVolumeMemoryBytes`를 추가해 `benchmark: dataset timing` 로그·JSON `dataset`/`assets`/`peak`에 기록했다. `tools/make_dataset_sweep.py`로 8³~128³ raw3 float32·256³ uint8(64MiB decoded)·32³ CSV/131KiB 스윕을 생성하고, `--stress --data on --data-path PATH`로 데이터셋 로딩 프레임·Ready 후 기준선·300프레임 수명을 검증하도록 확장했다. 측정에서 발견한 업로드마다 검증 compute 파이프라인을 재생성하는 비용은 `VolumeTexture`의 검증 파이프라인·descriptor·출력 buffer 재사용으로 줄였다. RelWithDebInfo 30/60 및 Debug 90/300 측정 결과는 [phase6-c4.md](../benchmarks/phase6/phase6-c4.md)에 표로 기록했다(요청 반환 0.004~0.005ms 데이터 크기 무관, 64MiB 디코딩 Ready 129ms·dropped 0, 16³~128³ volGpu 0.13~0.15ms 고정, 64KiB~16MiB 예산 uploadFrames 64→1·deferred 63→0, 로딩 중 fps 57.8/정상 60.9, 300프레임 stress baselineRestored=true·검증 오류 0). 기본값은 업로드 예산 16MiB·`--volume-size 32`·`DatasetLimits` 유지로 정했다.

### 6-C5 — 데이터 상태·파라미터 UI 연계 계약 (완료)

- **목표:** 7-D·Phase 8 데이터 UI와 헤드리스가 같은 계약으로 데이터·파라미터를 다루도록 중립 인터페이스를 고정한다.
- **작업 내용:** §2.1의 `DatasetMetadata`·`DatasetState`·`DatasetError`·`DatasetService` 읽기/요청/취소/교체 API와 상태 스냅숏을 문서화·구현한다.
  데이터·시각화 Parameter(정규화, TF/컬러맵 참조, 해상도, ray march, density/absorption/scattering, 클리핑, 샘플링 품질)의
  값 타입·범위·기본값·**적용 분류**·직렬화 키·검증 규칙을 중립 서술로 제공한다.
  7-A7 PropertyRegistry가 소비할 provider 어댑터를 연결하되 데이터 계층은 Editor/UI 타입을 포함하지 않는다.
  오류·진행률·상태 코드를 로그·리포트 JSON·헤드리스 출력에 동일하게 노출한다.
  프로젝트 저장을 위한 데이터셋 참조(경로·해시·메타데이터 요약)와 프리셋 참조 스키마를 정한다.
- **완료 조건:** 데이터 계층이 UI 라이브러리·Editor 헤더 없이 컴파일되고,
  상태·오류·진행률·파라미터 서술이 단위 테스트로 고정되며,
  같은 데이터·파라미터를 CLI·헤드리스·(7-D 이후) GUI가 같은 경로로 적용한다.
  계약 문서가 `docs/design/`에 갱신되고, 7-D·8-C가 재사용할 확장점이 명시된다.
- **구현:** `DatasetService`에 `request/replace/cancel/snapshot/activeSnapshot` 의미 API를 추가하고,
  `src/nxt/assets/dataset/data_parameter.hpp/.cpp`에 18개 중립 `DataParameterDescriptor`(키·타입·범위·옵션·기본값·적용 분류·단위),
  `DataParameterState`(교차 필드 검증 포함), 결정적 `nxt-data-parameters 1` 직렬화·파싱, `DataParameterProvider`(검증 후 callback 적용)를
  구현했다. `dataset_reference.hpp/.cpp`는 프로젝트용 `DatasetReference`(경로·해시·메타데이터 요약)와
  `PresetReference`(key·출처·파라미터 해시) 스키마·직렬화·검증을 제공한다. `Engine::dataParameterProvider()`·
  `EngineDesc::dataParameters`·`Engine::setDataParameter()`로 CLI·헤드리스 시작 설정과 Live 변경(ray march step은
  다음 프레임 push constant, TF 프리셋·컬러맵은 기존 예산 LUT 업로드)을 연결했고 `--data-param KEY=VALUE`가 같은
  descriptor 검증 경로를 쓴다. 데이터셋 상태·오류·진행률 로그/JSON 필드를 `id/generation/errorCategory/messageKey/recoverable`
  및 전체 메타데이터까지 맞추고 `benchmark: data parameters`·JSON `dataParameters`를 추가했다. 계약 표·확장점은
  [dataset-contract.md](../assets/dataset-contract.md) §11~§13과 [data-parameters.md](../design/03-pipeline/data-parameters.md)에 정리했고,
  데이터 계층은 `nxt_assets`에서 UI/Editor 헤더 없이 컴파일된다(단위 테스트 `data_parameter_test`, `dataset_reference_test`,
  `benchmark_log_test`, `options_test` 통과).

**Phase 6 완료 정의**

- [ ] 6-A/6-B의 기존 완료 조건과 측정 결과가 회귀 없이 유지된다.
- [ ] Compute 파이프라인·볼류메트릭·데이터 파이프라인이 검증되고 비용 표가 문서에 있다.
- [ ] raw·CSV 데이터가 로딩 worker·프레임 예산을 거쳐 화면에 반영되고, 메타데이터·상태·오류·진행률·취소 계약이 동작한다.
- [ ] Debug 검증 레이어 VUID/ERROR 0, ASan/UBSan 오류 0, TSan stress 통과.
- [ ] 300프레임 수명 stress 후 자원 수·바이트가 기준 상태로 복귀한다.
- [ ] Phase 8로 넘긴 도메인 항목(천문학·고급 포맷·고급 볼륨)이 부채 등록부에 정리되어 있다.

**게이트 C — Phase 6 종료 및 Phase 7 인계**

- 6-A/6-B/6-C의 정확성·수치 검증·비용 표가 문서에 → Phase 6 완료.
- `docs/benchmarks/phase6/phase6-baseline.md`에 데이터 파이프라인 기준선(데이터 크기·볼륨 해상도·입자 수·적용 분류별 지연)을 남긴다.
- Phase 8-C는 6-C5의 데이터 상태·파라미터·메타데이터 계약을 확장한다.
- 데이터셋 탐색·TF 편집·클리핑·프로브 UI는 Phase 7의 7-D로 인계한다.
- 도메인 확장(천문학, 의료 영상, 기후 데이터)은 [Phase 8](phase8.md)로 넘긴다.
- ray tracing · VRS · meshlet은 비용 근거가 생길 때 후속 후보로 기록한다.

---

## 7. 하지 않는 것

| 항목 | 이유 | 검토 시점 |
|---|---|---|
| 게임 엔진(오디오 · 스크립팅 · 애니메이션 타임라인) | 과학 시각화 범위를 넘는다 | 별도 프로젝트로 분리 |
| 7-D용 별도 UI 프레임워크·별도 패널/레이아웃/입력 루프 | Phase 7-A 공통 Editor를 재사용해야 한다 | 하지 않음 |
| 7-D용 별도 시뮬레이션 시간·제어 패널 | 7-A/7-B의 Simulation Control Bar·Controller를 재사용한다 | 하지 않음 |
| 천체 선택·천문 Inspector | Phase 8-A5 도메인 UI에서 다룬다 | [Phase 8-A](phase8.md) |
| 실시간 연체·유체 물리 | 강체는 [phase7.md](phase7.md)의 Jolt 어댑터로 처리하고, 연체·유체는 측정 후 | 8-B 결과 |
| 전용 compute 큐 · async compute 신설 | 5-C1/C3에 이미 구현됨(`--async-compute`, `ComputeQueue`). 6-A는 재사용하고 측정으로 기본값만 정한다 | 6-A4 결과 |
| 천문학·N-body 중력·floating origin·타임 워프 | 고정 스텝·단위·정밀도·상태 해시(7-B)가 먼저다 | [Phase 8-A](phase8.md) |
| Barnes-Hut · Fast Multipole | O(N²) 브루트 포스가 먼저, 천체 수 측정 후 | 8-A 결과 |
| 일반 상대성 이론 정밀 지오데식 | 뉴턴 중력 근사가 먼저, 정확성 요구 시 | 8-A2 결과 |
| FITS · HDF5 · DICOM 외부 라이브러리 | raw 3D · CSV 파서가 먼저, 필요시 연동 | [Phase 8-C](phase8.md) |
| 멀티 해상도 볼륨 · 등표면 추출(marching cubes) | 단일 해상도 레이 마칭이 먼저 | [Phase 8-B](phase8.md) |
| ray tracing · VRS · meshlet | 과학 시각화 핵심과 무관 | 후속 후보 |

---

## 8. 미해결 — 결정 시점

| 질문 | 결정 시점 | 초안의 가정 |
|---|---|---|
| 볼류메트릭 레이 마칭 스텝 수는? | 6-B4 (완료) | 64 기본, 품질·성능 트레이드오프 측정 후 고정 |
| 과학 데이터 포맷은 무엇부터 지원하는가? | 6-C1 | raw 3D · CSV부터, FITS·HDF5는 Phase 8-C |
| 데이터 로딩 진행률은 어디까지 제공하나? | 6-C2·6-C5 | 단계·바이트 기반(크기 미상이면 단계만) |
| 데이터 교체 실패 시 이전 데이터 유지 정책은? | 6-C2 | 새 데이터 `Ready` 전까지 이전 데이터 유지 |
| 의료 영상(CT/MRI)은 언제 넣는가? | 8-C | Phase 7-E 이후 도메인 확장으로 검토 |
| UI 라이브러리는 무엇을 쓰는가? | 7-A0 (Phase 7) | 후보 비교 후 결정, 어댑터 뒤에 격리. 7-D는 7-A 결정을 따른다 |
| TF 편집기의 적용 예산은? | 7-D2 | LUT 업로드 프레임 예산 분할, 완료까지 이전 LUT 유지 |
| 단면(clipping)은 어느 단계에서? | 7-D4 | 볼륨·입자에 공통 평면/박스, 7-A6 기즈모 재사용 |
| 프로브 값의 좌표·tf 표시 범위는? | 7-D4 | 월드·복셀·데이터 좌표, 원시·정규화 값, tf 색·불투명도 |
| N-body 솔버는 브루트 포스인가 Barnes-Hut인가? | 8-A4 | 브루트 포스 시작, 천체 수 측정 후 전환 |
| 천문 단위·정밀도 경계는? | 8-A·7-B0 | SI 단위, double 시뮬레이션·float32 렌더 |

---

## 9. 참고 문서

- [phase8.md](phase8.md) — 천문학·고급 볼류메트릭·과학 포맷 확장 인계 조건
- [phase5.md](phase5.md) — GPU 구동 렌더링·IBL·후처리 인계 조건
- [compute-pass.md](../design/03-pipeline/passes/compute-pass.md) — 5-C3 compute 패스·배리어·큐 동기화 계약
- [phase5-d5.md](../benchmarks/phase5/phase5-d5.md) — IBL·후처리 비용 기준선
- [phase5-d6.md](../benchmarks/phase5/phase5-d6.md) — Phase 5 유지보수 게이트 기준선
- [phase7.md](phase7.md) — 공통 Editor·Property/Command·시뮬레이션 시간·Jolt 물리 인계 조건
- [phase3.md](phase3.md) — 3D 카메라·변환·깊이 인계 조건
- [phase2.md](phase2.md) — AssetManager · SceneProxy · GPU 핸들 인계 조건
- [phase1.md](phase1.md) — 계측 · 기준선 · 이벤트 · 게이트 정책
- [pipeline.md](../design/03-pipeline/README.md) — 현재 프레임 기록 · 제출 · 리사이즈 순서
- [CODING_RULES.md](../CODING_RULES.md) — §9 Ownership, §10 API, §16 성능, §17 동시성, §19 구조
- [phase1-baseline.md](../benchmarks/phase1/phase1-baseline.md) — 10만 오브젝트 기준선과 한계
- [phase1-concurrency.md](../benchmarks/phase1/phase1-concurrency.md) — TSan · 스트레스 검증 방법
- [phase1-profiler-overhead.md](../benchmarks/phase1/phase1-profiler-overhead.md) — 계측 ON/OFF 비용
- [issues/0001-dzn-d32-sfloat-depth-clear.md](../issues/0001-dzn-d32-sfloat-depth-clear.md) — dzn 깊이 clear 제약
