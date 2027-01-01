# Phase 6 — 과학 시각화 기반(Scientific Visualization Foundation)

> **목표**: 유체·성운·과학 데이터 볼류메트릭 시각화와 **Compute 파이프라인** 등 과학 시뮬레이션 앱의 **공통 기반**을 만든다.
> 최종 산출물은 "완전한 과학 시뮬레이터"가 아니라 **Compute 파이프라인 · 볼류메트릭 렌더링 · 과학 데이터 파이프라인 · 탐색 상호작용**의 기반이다.
> 천문학(N-body·지오데식·floating origin)과 고급 포맷·고급 볼류메트릭은 기본 시뮬레이션 코어(Phase 7) 이후 **[Phase 8](phase8.md)로 분리**한다.

**상태**: 계획 초안.
Phase 5가 완료(5-D6 게이트 통과)되어 6-A 착수 가능하다.
6-D는 [phase7.md](phase7.md)의 7-A(입력·피킹·UI)와 7-B(시뮬레이션 시간·상태) 인계 후 착수한다.
도메인 확장(천문학·FITS/HDF5/DICOM·고급 볼륨)은 Phase 8이다.
아래 항목은 완료된 기능을 뜻하지 않는다.

> **번호 참고**: 기존 6-C(천문학 시각화)는 [Phase 8-A](phase8.md)로 옮겼다.
> 이후 단계는 6-A → 6-B → 6-C(과학 데이터 파이프라인) → 6-D(탐색·상호작용)로 재번호했다.

## 목차

- [Phase 6 — 과학 시각화 기반(Scientific Visualization Foundation)](#phase-6--과학-시각화-기반scientific-visualization-foundation)
  - [목차](#목차)
  - [1. 마일스톤과 게이트](#1-마일스톤과-게이트)
    - [착수 게이트 — Phase 5 인계](#착수-게이트--phase-5-인계)
  - [2. 공통 원칙](#2-공통-원칙)
    - [계층과 데이터 흐름](#계층과-데이터-흐름)
  - [3. 지표와 판정](#3-지표와-판정)
  - [4. 6-A — Compute 파이프라인](#4-6-a--compute-파이프라인)
    - [6-A1 — 입자·볼륨 갱신 compute 패스 (완료)](#6-a1--입자볼륨-갱신-compute-패스-완료)
    - [6-A2 — 렌더 그래프·큐 동기화 (완료)](#6-a2--렌더-그래프큐-동기화-완료)
    - [6-A3 — 입자 슬롯 상태 체이닝 (완료)](#6-a3--입자-슬롯-상태-체이닝-완료)
    - [6-A4 — Compute 측정 (완료)](#6-a4--compute-측정-완료)
  - [6-B — 볼류메트릭 렌더링](#6-b--볼류메트릭-렌더링)
    - [6-B1 — 볼륨 텍스처 계약 (완료)](#6-b1--볼륨-텍스처-계약-완료)
    - [6-B2 — 레이 마칭 패스 (완료)](#6-b2--레이-마칭-패스-완료)
    - [6-B3 — 전송 함수(tf) · 컬러맵 (완료)](#6-b3--전송-함수tf--컬러맵-완료)
    - [6-B4 — 볼류메트릭 측정 (완료)](#6-b4--볼류메트릭-측정-완료)
  - [6-C — 과학 데이터 파이프라인](#6-c--과학-데이터-파이프라인)
    - [6-C1 — 데이터 포맷 파서](#6-c1--데이터-포맷-파서)
    - [6-C2 — 볼륨 데이터 → 볼류메트릭 패스 연결](#6-c2--볼륨-데이터--볼류메트릭-패스-연결)
    - [6-C3 — 전송 함수(tf) 매핑](#6-c3--전송-함수tf-매핑)
    - [6-C4 — 과학 데이터 측정](#6-c4--과학-데이터-측정)
  - [6-D — 과학 데이터 탐색과 상호작용](#6-d--과학-데이터-탐색과-상호작용)
    - [6-D1 — 데이터 소스·뷰 프리셋](#6-d1--데이터-소스뷰-프리셋)
    - [6-D2 — 전송 함수·컬러맵 편집](#6-d2--전송-함수컬러맵-편집)
    - [6-D3 — 시뮬레이션 제어 패널](#6-d3--시뮬레이션-제어-패널)
    - [6-D4 — 선택·측정·단면](#6-d4--선택측정단면)
    - [6-D5 — 유지보수 게이트](#6-d5--유지보수-게이트)
  - [7. 하지 않는 것](#7-하지-않는-것)
  - [8. 미해결 — 결정 시점](#8-미해결--결정-시점)
  - [9. 참고 문서](#9-참고-문서)

---

## 1. 마일스톤과 게이트

| 마일스톤 | 답하려는 질문 | 산출물 |
|---|---|---|
| **6-A Compute 파이프라인** | GPU 컴퓨트로 입자·볼륨 데이터를 병렬로 갱신할 수 있나? | 5-C3 compute 인프라 재사용, 입자·볼륨 갱신 패스, 측정 |
| **6-B 볼류메트릭 렌더링** | 표면이 아닌 부피(유체, 성운, 강착 원반)를 시각화할 수 있나? | 레이 마칭, 볼류메트릭 텍스처, 전송 함수(tf), 컬러맵 |
| **6-C 과학 데이터 파이프라인** | raw 3D·CSV 데이터를 읽어 시각화할 수 있나? | 데이터 포맷 파서, 볼륨 업로드, tf 매핑 (멀티 해상도는 8-B) |
| **6-D 탐색·상호작용** | 데이터·전송 함수·시뮬레이션 시간을 창에서 직접 조작할 수 있나? | UI 패널, 뷰 프리셋, 피킹·선택, 단면 |

```text
Phase 5 인계 → 6-A → [게이트 A] → 6-B → [게이트 B] → 6-C → [게이트 C] → 6-D → [게이트 D]
             Compute      볼류메트릭      데이터 파이프라인      탐색·상호작용
```

정확성·수치 검증 게이트를 통과하지 못하면 다음 단계로 넘어가지 않는다.
성능 미달은 측정 구간과 원인을 기록하고, 해당 단계의 범위를 줄여 다시 검증한다.

### 착수 게이트 — Phase 5 인계

- Phase 5의 렌더 그래프 · 재질 · 그림자 · 인스턴싱 계약이 닫혀 있어야 한다.
- Phase 5 기준선(per-object vs instanced, 그림자 해상도·bias, bindless·간접·IBL·후처리·compute 비용)을 같은 빌드·환경에서 다시 잴 수 있어야 한다.
  IBL·후처리 기준선은 [phase5-d5.md](../benchmarks/phase5/phase5-d5.md), 유지보수 게이트는 [phase5-d6.md](../benchmarks/phase5/phase5-d6.md)에 있다.
- `src/nxt/renderer/graph/render_graph.hpp`, `src/nxt/renderer/passes/render_pass.hpp`, `src/nxt/renderer/passes/postprocess/compute_pass.hpp`, `src/nxt/renderer/compute/compute_queue.hpp`, `src/nxt/assets/types/cpu_material.hpp`(`MaterialDesc`), `src/nxt/engine/scene/material_snapshot.hpp`, `src/nxt/renderer/descriptor/material_set.hpp`가 Phase 5까지의 계약대로 구현되어 있어야 한다.
- 과학 시각화는 Compute와 볼류메트릭을 전제로 하므로, Phase 5가 끝나지 않았다면 6-A만 먼저 만들지 않는다.
- 6-D의 탐색·조작은 [phase7.md](phase7.md)의 7-A(입력·피킹·UI)와 7-B(시뮬레이션 시간·상태)를 재사용한다.
  7-A/B 없이 6-D를 먼저 만들지 않는다.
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
| **측정 후 최적화** | 볼류메트릭 해상도·LOD·스트리밍은 측정 후에만 도입한다 |
| **정확성 먼저** | 수치 변환은 단위 테스트와 해석적 해(해석적 솔루션)와 비교해 검증한다. 성능 판정은 Release/RelWithDebInfo에서 한다 |
| **기존 경로 유지** | 10만 삼각형 · Phase 2~5 렌더링 경로를 같은 빌드에서 전환·비교할 수 있게 둔다 |

### 계층과 데이터 흐름

```text
과학 데이터(raw 3D·CSV · Phase 8: FITS·HDF5·DICOM)
   ↓ 데이터 파서
CPU 볼륨/입자 데이터
   ↓ Compute 패스 (RenderGraph Compute 도메인 · ComputeQueue)
GPU 볼륨 텍스처 · 입자 버퍼
   ↓
렌더 그래프 (볼류메트릭 패스 · 메시 패스 · 후처리)
   ↓
화면
```

`renderer`는 `vk::`를 모르고, 그래프는 특정 백엔드를 모른다.
과학 데이터는 `engine`이 아니라 별도 데이터 계층에서 파싱해 렌더러에 전달한다.

---

## 3. 지표와 판정

| 지표 | 정의 |
|---|---|
| `compute ms` | GPU 컴퓨트 패스의 실행 시간. 기존 Phase 5 로그/JSON의 `compute`·`computeCpu`·`queueWait`·`computeDispatches`·`computeQueueActive` 필드를 재사용한다 |
| `particle count` | 시뮬레이션 중인 입자 수 |
| `volumetric ms` | 볼류메트릭 레이 마칭 패스의 GPU 시간 |
| `ray march steps` | 레이 마칭 한 광선당 보행 스텝 수 |
| `transfer function` | 사용 중인 전송 함수(tf)의 이름/파라미터 |
| `gpu frame` | timestamp start → end (Phase 1과 같은 정의) |
| `cpu frame` | 프레임 시작 → submit 반환 |
| `draw calls` | 제출한 draw 수 (visible / total) |
| `memory` | 볼륨 텍스처·입자 버퍼·과학 데이터별 현재/최대 바이트 |

> `n-body ms`, `energy conservation`, `orbit error`, `floating origin` 지표는 [Phase 8-A](phase8.md)로 옮겼다.
> Phase 6는 Compute·볼륨·데이터 경로만 잰다.

- 프레임 지표는 워밍업 60프레임을 제외하고 중앙값·p95로 기록한다.
- 수치 시뮬레이션은 단위 테스트와 해석적 해 비교를 병행한다.
- 볼류메트릭 렌더링은 레이 마칭 스텝 수와 이미지 품질을 함께 기록한다.
- 성능 판정은 Release/RelWithDebInfo에서 한다.
  Debug + 검증 레이어는 정확성 검증에 쓴다.
- 해상도, present 방식, 볼륨 해상도, 입자 수, 데이터 포맷, CPU/GPU/드라이버/컴파일러를 결과와 함께 기록한다.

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

**순서**: 6-A1 → 6-A2 → 6-A3 → 6-A4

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

## 6-B — 볼류메트릭 렌더링

**목표**: 표면이 아닌 부피(유체, 성운, 강착 원반)를 레이 마칭으로 시각화한다.

**제약**

- 첫 구현은 **정적 볼륨 텍스처 하나**를 레이 마칭으로 렌더링한다.
  동적 볼륨 업데이트는 [Phase 8-B](phase8.md)에서 6-A의 컴퓨트 결과와 연동한다.
- 전송 함수(tf)로 밀도·색을 매핑하고, 컬러맵(colormap)을 적용한다.
- 레이 마칭 스텝 수·최대 보행 거리를 파라미터로 두고, 품질과 성능을 트레이드오프한다.
- 기존 삼각형/메시 패스와 별도의 볼류메트릭 패스로 구현한다.
  패스 그래프에서 순서를 명시한다.
- `--volumetric on|off`, `--ray-march-steps N`로 같은 빌드에서 비교한다.

**순서**: 6-B1 → 6-B2 → 6-B3 → 6-B4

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

## 6-C — 과학 데이터 파이프라인

**목표**: raw 3D 배열·CSV 같은 기본 과학 데이터를 읽어 볼류메트릭·입자 시각화에 연결한다.

**제약**

- 첫 구현은 **간단한 볼륨 데이터(raw 3D 배열 또는 CSV)**를 읽어 볼류메트릭 패스에 연결하는 수준이다.
  FITS·HDF5·DICOM 같은 도메인 포맷은 [Phase 8](phase8.md)로 넘긴다.
- 데이터 파일 읽기·파싱은 로딩 worker에서 수행하고, GPU 볼륨 업로드는 `AssetLoader::pump()`(`Engine::pumpFrame()`에서 호출)의 프레임 예산 안에서 수행한다.
  메인 스레드는 대용량 데이터 로딩을 기다리지 않는다.
- 전송 함수(tf)로 과학 데이터 값을 색·투명도에 매핑한다.
- 멀티 해상도 볼륨(mipmap-like)은 [Phase 8](phase8.md)로 넘기고, 첫 구현은 단일 해상도로 시작한다.
- `--data on|off`, `--data-path <경로>`로 같은 빌드에서 비교한다.

**순서**: 6-C1 → 6-C2 → 6-C3 → 6-C4

### 6-C1 — 데이터 포맷 파서

- **목표:** 과학 데이터 포맷을 읽어 CPU 볼륨/입자 데이터로 변환한다.
- **작업 내용:** 최소한의 데이터 포맷(raw 3D, CSV)을 파싱하는 모듈을 만든다.
  FITS·HDF5·DICOM 같은 도메인 포맷은 [Phase 8](phase8.md)에서 다룬다.
  파일 읽기·파싱은 2-A/2-B의 비동기 로딩 경로와 같은 worker·완료 이벤트·`AssetLoader::pump()` 소비 구조로 연결한다.
- **완료 조건:** 테스트 데이터 파일을 읽어 볼륨 데이터로 변환하고, 검증 오류가 0이며, 메인 스레드가 파일 크기에 비례해 멈추지 않는다.

### 6-C2 — 볼륨 데이터 → 볼류메트릭 패스 연결

- **목표:** CPU에서 읽은 볼륨 데이터를 GPU 볼륨 텍스처로 업로드하고 레이 마칭으로 렌더링한다.
- **작업 내용:** 6-B의 볼륨 텍스처에 데이터를 업로드하고, 전송 함수(tf)로 과학 데이터 값을 색·투명도에 매핑한다.
  업로드는 `AssetLoader::pump()`의 프레임 예산 안에서 수행하고, 준비 전에는 빈 볼륨 또는 대체 값으로 그린다.
- **완료 조건:** 외부 데이터 파일이 볼류메트릭 패스에 반영되고, tf 변경에 따라 외관이 바뀌며, 업로드 중에도 프레임이 진행된다.

### 6-C3 — 전송 함수(tf) 매핑

- **목표:** 과학 데이터 값(예: CT 값, 온도, 밀도)을 색·투명도로 매핑하는 전송 함수를 제공한다.
- **작업 내용:** 1D 전송 함수(tf) 에디터를 만들고, 미리 정의된 tf(뼈·연조직·공기 등)를 제공한다.
- **완료 조건:** tf를 변경하면 볼류메트릭 렌더링 결과가 즉시 반영된다.

### 6-C4 — 과학 데이터 측정

- **목표:** 데이터 크기·볼륨 해상도가 비용에 미치는 영향을 잰다.
- **작업 내용:** 데이터 크기 스윕, 볼륨 해상도 스윕을 잰다.
  `request latency`, `upload CPU/GPU`, `volumetric ms`, `memory`, `gpu frame`, `upload deferred/dropped`를 기록한다.
- **완료 조건:** 비교 표와 기본값이 정해지고, 대용량 데이터도 메모리 상한 안에서 동작하며, 요청 반환 지연이 데이터 크기와 무관하다.

**게이트 C — 탐색·상호작용을 넣을 것인가**

- Compute · 볼류메트릭 · 데이터 파이프라인이 검증되고, 검증 오류 0, 비용 표가 문서에 → 6-D로 진행한다.
- 데이터 파이프라인이 메모리 상한을 넘거나 요청 지연이 데이터 크기에 비례하면 → 6-C1·6-C2의 예산·스트리밍을 먼저 고친다.
- 7-A(입력·피킹·UI)와 7-B(시간·상태)가 준비되지 않았다면 6-D를 시작하지 않는다.

---

## 6-D — 과학 데이터 탐색과 상호작용

**목표**: 창에서 직접 데이터 소스·전송 함수·시뮬레이션 시간을 조작하고, 볼륨·입자·천체를 선택해 값을 확인한다.
6-D는 새 렌더링 기능이 아니라 **Phase 7-A/B의 상호작용 기반을 과학 데이터에 연결하는 단계**다.

**제약**

- UI는 외부 라이브러리(Dear ImGui 후보)를 어댑터 뒤에 둔다.
  엔진 공개 헤더에 외부 타입을 노출하지 않고, 렌더러는 UI가 만든 draw 데이터만 소비한다.
- 입력·피킹·카메라·시간 제어는 7-A/B의 계약을 재사용한다.
  6-D에서 별도 입력 루프나 별도 시뮬레이션 시간을 만들지 않는다.
  기본 탐색 조작(룩·팬·돌리·부스트·일시정지)은 3-E에서 이미 동작하므로 6-D가 다시 만들지 않는다.
- 데이터 로딩·전송 함수 변경은 기존 로딩 worker·`AssetLoader::pump()` 예산을 유지한다.
  UI 조작이 메인 스레드를 파일 크기에 비례해 막지 않는다.
- `--ui on|off`, `--data-path <경로>`, `--tf <이름>`으로 같은 빌드에서 비교한다.
- 화면 캡처·해시(3-D0-2)로 UI on/off가 3D 결과를 바꾸지 않는지 확인한다.

**순서**: 6-D1 → 6-D2 → 6-D3 → 6-D4 → 6-D5

### 6-D1 — 데이터 소스·뷰 프리셋

- **목표:** 실행 중 데이터셋과 카메라 프리셋을 바꾼다.
- **작업 내용:** 데이터 경로 선택, 최근 데이터 목록, 카메라 북마크(위치·시선·FOV), 환경 프리셋(스카이박스·그리드·축·단위)을 UI에 연결한다.
  데이터 교체는 로딩 worker와 `AssetLoader::pump()`를 거치고, 준비 전에는 이전 데이터 또는 대체 값을 유지한다.
- **완료 조건:** 데이터 교체 중에도 프레임이 진행되고, 프리셋 복원이 같은 카메라·같은 환경·같은 화면 해시를 재현하며, 잘못된 경로가 명시적 오류로 끝난다.

### 6-D2 — 전송 함수·컬러맵 편집

- **목표:** 데이터 값 범위와 전송 함수를 창에서 직접 조정한다.
- **작업 내용:** 값 범위 클램프, 컬러맵 선택, tf 제어점 편집을 UI에 연결한다.
  변경은 1D tf 텍스처 업로드로 반영하고, 업로드 예산을 넘으면 프레임을 나눠 적용한다.
  기본 프리셋(뼈·연조직·공기 등)을 제공한다.
- **완료 조건:** tf 변경이 다음 프레임 안에 반영되고, 업로드가 예산을 넘지 않으며, 같은 tf·같은 데이터가 같은 화면 해시를 낸다.

### 6-D3 — 시뮬레이션 제어 패널

- **목표:** 시간 배율·일시정지·단일 스텝·파라미터·시드를 창에서 제어한다.
- **작업 내용:** 7-B의 시간·상태 계약에 연결되는 제어 패널을 만든다.
  일시정지, 한 스텝, 배율 변경, 재시작(시드 고정), 파라미터 변경을 제공한다.
  결정적 재실행을 위해 입력 시드·스텝 수·파라미터를 리포트에 남긴다.
- **완료 조건:** 같은 시드·같은 스텝 수가 같은 상태 해시를 내고, 일시정지·재개·단일 스텝이 프레임 루프와 교착 없이 동작한다.

### 6-D4 — 선택·측정·단면

- **목표:** 볼륨·입자를 선택해 좌표와 값을 확인하고 단면을 자른다.
- **작업 내용:** 7-A의 피킹을 볼류메트릭·입자에 연결한다.
  선택 항목의 월드 좌표(4-A5 그리드 단위·축과 일치), 데이터 값, tf 매핑 결과를 표시한다.
  클리핑 평면/박스로 단면을 자르고, 단면 위치를 UI로 조정한다.
  천체 선택은 Phase 8-A의 천체 시각화와 함께 붙인다.
- **완료 조건:** 선택 결과가 화면·로그에서 일치하고, 단면 on/off가 화면 해시로 판정되며, 피킹이 프레임 예산 안에서 끝난다.

### 6-D5 — 유지보수 게이트

- **목표:** Phase 6에서 늘어난 데이터·UI·시뮬레이션 경로의 부채를 닫고 Phase 7 통합 기준선으로 넘긴다.
- **작업 내용:** ASan/UBSan과 TSan stress를 데이터 로딩·UI·시뮬레이션 상태 갱신에 적용한다.
  300프레임 수명 stress에서 볼륨 텍스처·tf·UI 자원이 기준 상태로 돌아오는지 확인한다.
  입력 지연·피킹 지연·시뮬레이션 스텝 시간을 기준선으로 남기고, 파일·함수 크기·모듈 경계·문서 드리프트를 점검한다.
- **완료 조건:** sanitizer 오류 0, 수명 stress 통과, 상태 해시 결정성 유지, 입력·피킹 지연이 기준선 이내, 부채 등록부 갱신.

**Phase 6 완료 정의**

- [ ] Compute 파이프라인·볼류메트릭·데이터 파이프라인이 검증되고 비용 표가 문서에 있다.
- [ ] raw·CSV 데이터가 로딩 worker·프레임 예산을 거쳐 화면에 반영된다.
- [ ] tf·컬러맵·시뮬레이션 제어가 창에서 동작하고, 같은 입력이 같은 상태 해시를 낸다.
- [ ] 피킹·선택·단면이 화면과 로그에서 일치한다.
- [ ] Debug 검증 레이어 VUID/ERROR 0, ASan/UBSan 오류 0, TSan stress 통과.
- [ ] 300프레임 수명 stress 후 자원 수·바이트가 기준 상태로 복귀한다.
- [ ] Phase 5·Phase 7 기준선 대비 회귀가 임계값 이내이고, 통합 기준선 문서가 있다.
- [ ] Phase 8로 넘긴 도메인 항목(천문학·고급 포맷·고급 볼륨)이 부채 등록부에 정리되어 있다.

**게이트 D — Phase 6 종료 및 통합 기준선 인계**

- 과학 시각화의 정확성·수치 검증·비용 표가 문서에 → Phase 6 완료.
- `docs/benchmarks/phase6/phase6-baseline.md`에 통합 기준선(데이터 크기·볼륨 해상도·입자 수·시뮬레이션 스텝)을 남긴다.
- 도메인 확장(천문학, 의료 영상, 기후 데이터)은 [Phase 8](phase8.md)로 넘긴다.
- ray tracing · VRS · meshlet은 비용 근거가 생길 때 후속 후보로 기록한다.

---

## 7. 하지 않는 것

| 항목 | 이유 | 검토 시점 |
|---|---|---|
| 게임 엔진(오디오 · 스크립팅 · 완전한 에디터) | 과학 시각화 범위를 넘는다 | 별도 프로젝트로 분리 |
| 실시간 연체·유체 물리 | 강체는 [phase7.md](phase7.md)의 Bullet 어댑터로 처리하고, 연체·유체는 측정 후 | 7-C 결과 |
| 전용 compute 큐 · async compute 신설 | 5-C1/C3에 이미 구현됨(`--async-compute`, `ComputeQueue`). 6-A는 재사용하고 측정으로 기본값만 정한다 | 6-A4 결과 |
| 천문학·N-body 중력·floating origin·타임 워프 | 고정 스텝·단위·정밀도·상태 해시(7-B)가 먼저다 | [Phase 8-A](phase8.md) |
| Barnes-Hut · Fast Multipole | O(N²) 브루트 포스가 먼저, 천체 수 측정 후 | 8-A4 결과 |
| 일반 상대성 이론 정밀 지오데식 | 뉴턴 중력 근사가 먼저, 정확성 요구 시 | 8-A2 결과 |
| FITS · HDF5 · DICOM 외부 라이브러리 | raw 3D · CSV 파서가 먼저, 필요시 연동 | [Phase 8-C](phase8.md) |
| 멀티 해상도 볼륨 · 등표면 추출(marching cubes) | 단일 해상도 레이 마칭이 먼저 | [Phase 8-B](phase8.md) |
| ray tracing · VRS · meshlet | 과학 시각화 핵심과 무관 | 후속 후보 |

---

## 8. 미해결 — 결정 시점

| 질문 | 결정 시점 | 초안의 가정 |
|---|---|---|
| 볼류메트릭 레이 마칭 스텝 수는? | 6-B4 | 품질·성능 트레이드오프 후 고정 |
| 과학 데이터 포맷은 무엇부터 지원하는가? | 6-C1 | raw 3D · CSV부터, FITS·HDF5는 Phase 8-C |
| 의료 영상(CT/MRI)은 언제 넣는가? | 8-C | Phase 7-D 이후 도메인 확장으로 검토 |
| UI 라이브러리는 무엇을 쓰는가? | 6-D1 | Dear ImGui 후보, 어댑터 뒤에 격리 |
| 단면(clipping)은 어느 단계에서? | 6-D4 | 볼륨·입자에 공통 평면/박스 |
| N-body 솔버는 브루트 포스인가 Barnes-Hut인가? | 8-A4 | 브루트 포스 시작, 천체 수 측정 후 전환 |
| 천문 단위·정밀도 경계는? | 8-A·7-B0 | SI 단위, double 시뮬레이션·float32 렌더 |

---

## 9. 참고 문서

- [phase8.md](phase8.md) — 천문학·고급 볼류메트릭·과학 포맷 확장 인계 조건
- [phase5.md](phase5.md) — GPU 구동 렌더링·IBL·후처리 인계 조건
- [compute-pass.md](../design/03-pipeline/passes/compute-pass.md) — 5-C3 compute 패스·배리어·큐 동기화 계약
- [phase5-d5.md](../benchmarks/phase5/phase5-d5.md) — IBL·후처리 비용 기준선
- [phase5-d6.md](../benchmarks/phase5/phase5-d6.md) — Phase 5 유지보수 게이트 기준선
- [phase7.md](phase7.md) — 입력·피킹·UI·시뮬레이션 시간·Bullet 물리 인계 조건
- [phase3.md](phase3.md) — 3D 카메라·변환·깊이 인계 조건
- [phase2.md](phase2.md) — AssetManager · SceneProxy · GPU 핸들 인계 조건
- [phase1.md](phase1.md) — 계측 · 기준선 · 이벤트 · 게이트 정책
- [pipeline.md](../design/03-pipeline/README.md) — 현재 프레임 기록 · 제출 · 리사이즈 순서
- [CODING_RULES.md](../CODING_RULES.md) — §9 Ownership, §10 API, §16 성능, §17 동시성, §19 구조
- [phase1-baseline.md](../benchmarks/phase1/phase1-baseline.md) — 10만 오브젝트 기준선과 한계
- [phase1-concurrency.md](../benchmarks/phase1/phase1-concurrency.md) — TSan · 스트레스 검증 방법
- [phase1-profiler-overhead.md](../benchmarks/phase1/phase1-profiler-overhead.md) — 계측 ON/OFF 비용
- [issues/0001-dzn-d32-sfloat-depth-clear.md](../issues/0001-dzn-d32-sfloat-depth-clear.md) — dzn 깊이 clear 제약
