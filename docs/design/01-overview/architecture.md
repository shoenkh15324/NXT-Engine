# NXT Engine 아키텍처

NXT Engine이 어떻게 구성되어 있는지, 각 레이어가 어떤 역할을 하는지 설명합니다.

초보자도 "전체 그림"을 그릴 수 있도록, 중요한 개념만 추려서 설명합니다.

---

## 1. 큰 그림

NXT Engine은 다음과 같은 레이어로 구성됩니다.

```
┌─────────────────────────────────────┐
│  앱 (Sandbox)                        │  ← 사용자가 직접 만지는 부분
├─────────────────────────────────────┤
│  Engine                             │  ← 모든 서브시스템을 조립하고 관리
├─────────────────────────────────────┤
│  Renderer                           │  ← 실제 GPU 그림 그리기
│  assets (AsyncMeshLoader 등)         │  ← 메시 파일 로딩 (2-A)
├─────────────────────────────────────┤
│  core (Jobs, Time, Diagnostics)     │  ← 병렬 처리, 시간, 로깅 등 기초
├─────────────────────────────────────┤
│  graphics (RHI + Vulkan 백엔드)      │  ← GPU와 통신하는 최하위 층
├─────────────────────────────────────┤
│  platform (윈도우, 파일 시스템)      │  ← 운영체제와 연결
└─────────────────────────────────────┘
```

위에서 아래로 갈수록 "사용자에 가까움"이고, 아래에서 위로 갈수록 "GPU와 하드웨어에 가까움"입니다.

---

## 2. 각 레이어별 책임

| 레이어 | 주요 컴포넌트 | 책임 |
|---|---|---|
| **앱** | `apps/sandbox` | 사용자 인터페이스, 명령행 인자, 메시 경로 지정 |
| **Engine** | `Engine`, `FrameLoop`, `World` | 창, 디바이스, 렌더러 등을 조립하고 프레임 루프를 돌림 |
| **Renderer** | `Renderer`, `MeshRegistry`, `MeshUploader`, `TrianglePass` | 월드 객체를 화면에 그림. 썰링, 그리기 명령 기록 |
| **assets** | `AssetManager`, `AsyncMeshLoader`, `gltf_loader` | glTF 파일을 읽고 CPU 메시로 파싱, GPU로 올릴 준비 |
| **core** | `jobs`, `time`, `diagnostics` | 병렬 작업 스케줄링, 시간 측정, 로깅, assert |
| **graphics** | `RHI`, Vulkan 백엔드 | Vulkan API 호출, 버퍼·이미지·파이프라인 생성 |
| **platform** | `Window`, `filesystem` | 운영체제 창, 파일 읽기 등 플랫폼 의존 기능 |

---

## 3. 데이터가 흐르는 경로 (메시 로딩 예시)

사용자가 `--mesh fixtures/gltf/triangle_indexed.gltf`를 지정하면, 데이터는 다음과 같은 경로를 거칩니다.

```
1. 파일 시스템 (platform)
   └─ glTF 파일 (.gltf 또는 .glb) 읽기

2. glTF 파싱 (assets/gltf_loader)
   └─ JSON/바이너리를 파싱 → CpuMesh (CPU 메모리)

3. 비동기 로딩 (assets/AsyncMeshLoader)
   └─ worker 스레드에서 파싱 → 완료 이벤트 → 메인 스레드 전달

4. 애셋 관리 (assets/AssetManager)
   └─ CpuMesh를 보관, 핸들로 관리, unload 시 해제

5. GPU 업로드 (renderer/MeshUploader)
   └─ CpuMesh → staging → device-local GPU 버퍼 (GpuMesh)

6. 메시 등록 (renderer/MeshRegistry)
   └─ GpuMesh를 핸들과 함께 보관, World에 핸들 전달

7. 그리기 (renderer/Renderer)
   └─ WorldObject의 메시 핸들로 GPU 버퍼 찾아서 draw 호출
```

이 흐름은 2-A(메시 로딩) 단계에서 구현된 내용입니다. 2-A7은 이 흐름 중 **실패 시 기존 씬 유지**와 **종료 시 모든 자원 소유자 정리**를 검증하는 작업입니다.

---

## 4. 스레드 모델

NXT Engine은 크게 두 가지 스레드 그룹을 가집니다.

| 스레드 그룹 | 역할 | 예시 |
|---|---|---|
| **메인 스레드** | 이벤트 처리, 프레임 루프, 메시 요청, World 업데이트 | `Engine::run()`, `pumpFrame()` |
| **워커 스레드** | 병렬 썰링, 메시 파일 읽기·파싱 | `Scheduler`의 worker, `AsyncMeshLoader`의 worker |

메인 스레드가 프레임을 계속 그리는 동안, 워커 스레드가 메시 파일을 읽고 파싱합니다. 그래서 큰 파일을 로드해도 화면이 멈추지 않습니다.

---

## 5. 코드 위치

| 목적 | 경로 |
|---|---|
| 엔진 진입점 | `apps/sandbox/main.cpp` |
| 엔진 핵심 | `src/nxt/engine/engine.cpp`, `engine.hpp` |
| 렌더러 | `src/nxt/renderer/renderer.cpp`, `renderer.hpp` |
| 잡 시스템 | `src/nxt/core/jobs/` |
| 애셋 로딩 | `src/nxt/assets/` |
| RHI / Vulkan | `src/nxt/graphics/` |
| 플랫폼 | `src/nxt/platform/` |
