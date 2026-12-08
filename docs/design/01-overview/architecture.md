# NXT Engine 아키텍처

NXT Engine이 어떻게 구성되어 있는지, 각 레이어가 어떤 역할을 하는지 설명합니다.

초보자도 "전체 그림"을 그릴 수 있도록, 중요한 개념만 추려서 설명합니다.

---

## 1. 큰 그림

NXT Engine은 다음과 같은 레이어로 구성됩니다.

```mermaid
flowchart BT
    subgraph App["앱 (Sandbox)"]
        A["앱 (Sandbox)"]
    end
    subgraph Engine["엔진"]
        E["Engine - 서브시스템 조립 및 관리"]
    end
    subgraph Renderer["렌더러"]
        R["Renderer - 실제 GPU 그림 그리기"]
        assets["assets - 메시 파일 로딩 (2-A)"]
    end
    subgraph Core["코어 (Jobs, Time, Diagnostics)"]
        C["core - 병렬 처리, 시간, 로깅"]
    end
    subgraph Graphics["그래픽스 (RHI + Vulkan 백엔드)"]
        G["graphics - GPU와 통신하는 최하위 층"]
    end
    subgraph Platform["플랫폼 (윈도우, 파일 시스템)"]
        P["platform - 운영체제와 연결"]
    end

    A --> E
    E --> R
    E --> assets
    R --> C
    assets --> C
    C --> G
    G --> P

    classDef app fill:#e1f5fe,stroke:#01579b
    classDef engine fill:#e8f5e9,stroke:#1b5e20
    classDef renderer fill:#fff3e0,stroke:#e65100
    classDef core fill:#f3e5f5,stroke:#4a148c
    classDef graphics fill:#ffebee,stroke:#b71c1c
    classDef platform fill:#e0f2f1,stroke:#004d40

    class A app
    class E engine
    class R,assets renderer
    class C core
    class G graphics
    class P platform
```

위에서 아래로 갈수록 "사용자에 가까움"이고, 아래에서 위로 갈수록 "GPU와 하드웨어에 가까움"입니다.

---

## 2. 각 레이어별 책임

| 레이어 | 주요 컴포넌트 | 책임 |
|---|---|---|
| **앱** | `apps/sandbox` | 사용자 인터페이스, 명령행 인자, 메시·텍스처 경로 지정 |
| **Engine** | `Engine`, `FrameLoop`, `World` | 창, 디바이스, 렌더러 등을 조립하고 프레임 루프를 돌림 |
| **Renderer** | `Renderer`, `MeshRegistry`, `MeshUploader`, `TextureRegistry`, `TextureUploader`, `TrianglePass` | 월드 객체를 화면에 그림. 컬링, 그리기 명령 기록, sampler·descriptor 소유 |
| **assets** | `AssetManager`, `AsyncAssetLoader`, `gltf_loader`, `gltf_texture`, `image_decoder` | glTF 파일을 읽고 CPU 메시·이미지로 파싱, GPU로 올릴 준비 |
| **core** | `jobs`, `time`, `diagnostics` | 병렬 작업 스케줄링, 시간 측정, 로깅, assert |
| **graphics** | `RHI`, Vulkan 백엔드 | Vulkan API 호출, 버퍼·이미지·파이프라인·sampler·descriptor 생성 |
| **platform** | `Window`, `filesystem` | 운영체제 창, 파일 읽기 등 플랫폼 의존 기능 |

---

## 3. 데이터가 흐르는 경로 (메시 로딩 예시)

사용자가 `--mesh fixtures/gltf/triangle_indexed.gltf`를 지정하면, 데이터는 다음과 같은 경로를 거칩니다.

```mermaid
flowchart LR
    subgraph FS["파일 시스템 (platform)"]
        FS1[".gltf / .glb 읽기"]
    end
    subgraph GLTF["glTF 파싱 (assets/gltf_loader)"]
        GLTF1["JSON/바이너리 파싱"]
        GLTF2["CpuMesh 생성 - CPU 메모리"]
    end
    subgraph Loader["비동기 로딩 (assets/AsyncAssetLoader)"]
        L1["worker 스레드에서 파싱"]
        L2["완료 이벤트 생성"]
        L3["메인 스레드 전달"]
    end
    subgraph AM["애셋 관리 (assets/AssetManager)"]
        AM1["CpuMesh 보관 - 핸들로 관리"]
        AM2["unload 시 해제"]
    end
    subgraph Uploader["GPU 업로드 (renderer/MeshUploader)"]
        U1["CpuMesh → staging"]
        U2["staging → device-local GPU 버퍼"]
        U3["GpuMesh 생성"]
    end
    subgraph Registry["메시 등록 (renderer/MeshRegistry)"]
        Reg1["GpuMesh + 핸들 보관"]
        Reg2["World에 핸들 전달"]
    end
    subgraph Draw["그리기 (renderer/Renderer)"]
        D1["WorldObject 메시 핸들 조회"]
        D2["GPU 버퍼 draw 호출"]
    end

    FS1 --> GLTF1
    GLTF1 --> GLTF2
    GLTF2 --> L1
    L1 --> L2
    L2 --> L3
    L3 --> AM1
    AM1 --> AM2
    AM2 --> U1
    U1 --> U2
    U2 --> U3
    U3 --> Reg1
    Reg1 --> Reg2
    Reg2 --> D1
    D1 --> D2

    classDef fs fill:#e1f5fe,stroke:#01579b
    classDef gltf fill:#e8f5e9,stroke:#1b5e20
    classDef loader fill:#fff3e0,stroke:#e65100
    classDef am fill:#f3e5f5,stroke:#4a148c
    classDef uploader fill:#ffebee,stroke:#b71c1c
    classDef registry fill:#e0f2f1,stroke:#004d40
    classDef draw fill:#fce4ec,stroke:#880e4f

    class FS1 fs
    class GLTF1,GLTF2 gltf
    class L1,L2,L3 loader
    class AM1,AM2 am
    class U1,U2,U3 uploader
    class Reg1,Reg2 registry
    class D1,D2 draw
```

이 흐름은 2-A(메시 로딩) 단계에서 구현된 내용입니다. 2-A7은 이 흐름 중 **실패 시 기존 씬 유지**와 **종료 시 모든 자원 소유자 정리**를 검증하는 작업입니다.

2-B의 텍스처 경로도 같은 `AsyncAssetLoader`를 씁니다. `--texture` 요청은 GPU 핸들을
예약한 뒤 worker에서 glTF 이미지를 디코딩하고, `Engine::pumpAssets()`가 예산 안에서
`TextureUploader` 업로드 → `TextureRegistry::fill()`로 예약 슬롯을 채웁니다. 업로드
완료 전에는 `TrianglePass`가 1x1 흰색 fallback으로 그립니다. 자세한 흐름은
[texture-loading.md](../04-data-flow/texture-loading.md)를 참고하세요.

---

## 4. 스레드 모델

NXT Engine은 크게 두 가지 스레드 그룹을 가집니다.

| 스레드 그룹 | 역할 | 예시 |
|---|---|---|
| **메인 스레드** | 이벤트 처리, 프레임 루프, 메시 요청, World 업데이트 | `Engine::run()`, `pumpFrame()` |
| **워커 스레드** | 병렬 컬링, 메시 파일 읽기·파싱, 텍스처 디코딩 | `Scheduler`의 worker, `AsyncAssetLoader`의 worker |

메인 스레드가 프레임을 계속 그리는 동안, 워커 스레드가 메시 파일을 읽고 파싱합니다. 그래서 큰 파일을 로드해도 화면이 멈추지 않습니다.

---

## 5. 코드 위치

| 목적 | 경로 |
|---|---|
| 엔진 진입점 | `apps/sandbox/main.cpp` |
| 엔진 핵심 | `src/nxt/engine/engine.cpp`, `engine.hpp` |
| 렌더러 | `src/nxt/renderer/renderer.cpp`, `renderer.hpp` |
| 텍스처 업로드·registry | `src/nxt/renderer/texture/` |
| 잡 시스템 | `src/nxt/core/jobs/` |
| 애셋 로딩 | `src/nxt/assets/` |
| RHI / Vulkan | `src/nxt/graphics/` |
| 플랫폼 | `src/nxt/platform/` |