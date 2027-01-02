# NXT Engine 아키텍처

NXT Engine이 어떻게 구성되어 있는지, 각 레이어가 어떤 역할을 하며 Phase 4·5에서 렌더링 구조가 어떻게 확장되었는지 설명합니다.

초보자도 "전체 그림"을 그릴 수 있도록, 중요한 개념만 추려서 설명합니다.
Phase 4·5의 정확한 계약과 측정값은 [phase4.md](../../roadmap/phase4.md), [phase5.md](../../roadmap/phase5.md), [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md), [phase5-d6.md](../../benchmarks/phase5/phase5-d6.md)에 있고, 이 문서는 구조와 "무엇을 왜 만들었는지"를 이해하는 데 집중합니다.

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
| **Engine** | `Engine`, `FrameLoop`, `World` | 창, 디바이스, 렌더러 등을 조립하고 프레임 루프를 돌림. 컬링 뒤 배치 목록과 FrameContext를 만들어 Renderer에 넘김 |
| **Renderer** | `Renderer`, `RenderGraph`, `TransientPool`, `ScenePass`, `EnvironmentPass`, `ShadowPass`, `CopyPass`, `BatchList`, `InstanceUploader`, `MeshRegistry`, `MeshUploader`, `TextureRegistry`, `TextureUploader` | 월드 객체를 화면에 그림. 컬링, 배칭·인스턴스 업로드, 렌더 그래프 구성, 그림자·하늘·그리드·복사 패스 기록, sampler·descriptor 소유 |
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
        Reg2["World의 SceneProxy에 핸들 전달"]
    end
    subgraph Draw["그리기 (renderer/ScenePass)"]
        D1["SceneProxy 메시 핸들 조회"]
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

이 흐름은 2-A(메시 로딩) 단계에서 구현된 내용입니다.
2-A7은 이 흐름 중 **실패 시 기존 씬 유지**와 **종료 시 모든 자원 소유자 정리**를 검증하는 작업입니다.
비동기 로딩의 시간 순서와 씬 세대·취소 규칙은 [async-asset-loading.md](../03-pipeline/async-asset-loading.md)에 있습니다.

2-B의 텍스처 경로도 같은 `AsyncAssetLoader`를 씁니다.
`--texture` 요청은 GPU 핸들을 예약한 뒤 worker에서 glTF 이미지를 디코딩하고, `AssetLoader::pump()`가 예산 안에서 `TextureUploader` 업로드 → `TextureRegistry::fill()`로 예약 슬롯을 채웁니다.
업로드 완료 전에는 `ScenePass`가 1x1 흰색 fallback으로 그립니다.
자세한 흐름은 [texture-loading.md](../04-data-flow/texture-loading.md)를 참고하세요.

---

## 4. 스레드 모델

NXT Engine은 크게 두 가지 스레드 그룹을 가집니다.

| 스레드 그룹 | 역할 | 예시 |
|---|---|---|
| **메인 스레드** | 이벤트 처리, 프레임 루프, 메시 요청, World 업데이트, 렌더 기록 | `Engine::run()`, `pumpFrame()`, `Renderer::record()` |
| **워커 스레드** | 병렬 컬링, 메시 파일 읽기·파싱, 텍스처 디코딩 | `Scheduler`의 worker, `AsyncAssetLoader`의 worker |

메인 스레드가 프레임을 계속 그리는 동안, 워커 스레드가 메시 파일을 읽고 파싱합니다.
그래서 큰 파일을 로드해도 화면이 멈추지 않습니다.
프레임용 worker와 로딩 worker는 별도 `Scheduler`를 쓰므로, 긴 파싱이 컬링 대기 시간을 막지 않습니다.

---

## 5. 렌더링 아키텍처 (Phase 4·5)

Phase 4 이전에는 `ScenePass` 하나가 화면에 보이는 오브젝트를 모두 그렸습니다.
그 구조는 단순했지만, 패스 사이의 순서와 자원 수명을 관리하는 규칙이 없었고, 재질·조명·그림자도 없었으며, 오브젝트가 10만 개가 되면 draw 호출을 10만 번 가까이 기록해야 했습니다.

Phase 4는 이 문제를 네 갈래로 해결했습니다.

| 갈래 | 질문 | 결과 |
|---|---|---|
| 4-A 렌더 그래프 | 여러 패스를 어떤 순서로 실행하고, 중간 이미지는 언제 만들고 버릴 것인가? | `RenderGraph`와 `TransientPool`이 패스 순서·배리어·임시 자원 수명을 관리합니다. |
| 4-B 재질과 조명 | 표면의 색·금속성·거칠기를 데이터로 표현하고 빛을 계산할 수 있는가? | base color 텍스처와 metallic/roughness를 재질로 넘기고, 방향광 하나로 Lambert + GGX 조명을 계산합니다. |
| 4-C 그림자 | 빛 시점에서 깊이를 한 번 더 그려서 그림자를 만들 수 있는가? | `ShadowPass`가 2048×2048 깊이 맵을 만들고, 본 패스가 bias와 PCF로 그림자를 샘플링합니다. |
| 4-D draw 호출 절감 | 10만 오브젝트의 draw 호출 비용을 줄일 수 있는가? | 메시·재질·파이프라인이 같은 오브젝트를 배치로 묶고, 배치 하나를 인스턴스 draw 하나로 그립니다. |

이제 기본 실행은 3D 데모 씬을 보여 주고, `multipass`, `shadow`, `lighting`, `instancing`, `ibl`, `postprocess`가 기본으로 켜져 있습니다.
GPU 컬링, 다중 간접, 비동기 compute, 전용 transfer 큐 경로는 Phase 5의 opt-in 기능입니다.

### 5.1 꼭 알아야 할 용어

| 용어 | 쉬운 설명 |
|---|---|
| 패스 (pass) | 한 번에 화면을 그리는 작업 단계입니다. 예를 들어 그림자 패스, 하늘 패스, 씬 패스, 그리드 패스, 복사 패스가 있습니다. |
| 렌더 그래프 (RenderGraph) | 패스들이 어떤 자원을 읽고 쓰는지 먼저 선언하면, 실행 순서와 필요한 이미지 배리어를 자동으로 정해 주는 장치입니다. |
| 자원 (resource) | 패스가 읽거나 쓰는 이미지·버퍼입니다. swapchain 이미지, 깊이 버퍼, 그림자 맵, 중간 색상 이미지가 여기에 해당합니다. |
| persistent 자원 | 여러 프레임 동안 살아 있는 자원입니다. swapchain 이미지, 깊이 이미지, 그림자 맵이 대표적입니다. |
| transient 자원 | 한 프레임 안에서만 필요한 임시 자원입니다. 멀티패스의 중간 색상 이미지가 여기에 해당합니다. |
| 배리어 (barrier) | GPU가 이미지의 용도를 바꾸기 전에 "이전 작업이 끝난 뒤 다음 작업을 시작하라"고 순서를 맞추는 명령입니다. |
| 파이프라인 (pipeline) | 셰이더, 정점 배치, 깊이 테스트, 블렌딩 같은 그리기 상태를 하나로 묶은 규칙입니다. |
| descriptor set | 셰이더가 텍스처나 uniform buffer를 찾을 수 있도록 묶어 둔 주소록입니다. 이 엔진은 set 0을 프레임 공통 값, set 1을 base color 텍스처·재질, set 2를 그림자 값, set 3을 후처리 gain, set 4를 다중 간접 오브젝트 레코드, set 5를 IBL 환경 샘플러로 씁니다. |
| push constant | draw 직전에 셰이더로 바로 보내는 작은 값 묶음입니다. 오브젝트 변환·색·metallic·roughness를 보낼 때 씁니다. |
| 재질 (material) | 표면이 빛을 어떻게 반사하는지 나타내는 값입니다. base color, base color 텍스처, metallic, roughness가 있습니다. |
| BRDF | 표면에 빛이 들어왔을 때 어느 방향으로 얼마나 반사되는지 계산하는 함수입니다. 현재는 Lambert 확산 + GGX 거친 표면 반사를 씁니다. |
| 그림자 맵 (shadow map) | 빛 위치에서 장면을 한 번 그려서 각 픽셀까지의 가장 가까운 깊이를 저장한 이미지입니다. 본 패스는 이 깊이와 현재 픽셀 깊이를 비교해 그림자를 판정합니다. |
| bias | 그림자 맵을 샘플링할 때 현재 픽셀과 깊이를 비교하기 전에 살짝 밀어 주는 값입니다. 자기 그림자가 표면에 얼룩처럼 생기는 acne를 줄입니다. |
| PCF | 그림자 경계를 부드럽게 만들기 위해 주변 텍셀을 여러 번 샘플링해 평균 내는 방법입니다. 현재 3×3 PCF를 씁니다. |
| 배치 (batch) | 메시·재질·파이프라인 상태가 같은 오브젝트를 한 묶음으로 모은 것입니다. 이 엔진은 배치 하나를 draw 하나로 그립니다. |
| 인스턴싱 (instancing) | 같은 메시를 여러 위치에 그릴 때, 메시는 한 번만 두고 위치와 색만 인스턴스별 데이터로 바꿔 여러 개를 한 번에 그리는 방법입니다. |
| addObject / requestMesh | 씬에 오브젝트를 넣는 두 가지 방법입니다. `addObject`는 메시 없이 바로 넣고, `requestMesh`는 파일을 비동기로 읽어서 나중에 게시합니다. |
| `SceneProxy` | 렌더러가 실제로 그리는 오브젝트 스냅샷입니다. 예전 이름 `WorldObject`는 같은 타입의 별칭입니다. |

용어가 더 궁금하면 [용어 사전](../00-glossary.md)을 보세요.

### 5.2 한 프레임의 큰 흐름

기본 설정에서 `Engine::recordFrame`은 카메라와 프러스텀을 계산한 뒤 `Renderer::cull`로 visible 목록을 만들고, `instancing`이 켜져 있으면 `buildBatches`로 배치 목록을 만듭니다.
그리고 환경 설정·조명·DrawList·BatchList를 `FrameContext`에 담아 `Renderer::record`에 넘깁니다.

`Renderer::record`는 `RenderGraph`에 shadow → sky → scene → grid → copy 패스를 선언하고, `InstanceUploader`로 인스턴스 데이터를 올린 뒤 그래프를 실행합니다.
`ScenePass`는 재질·조명·그림자를 적용하고, 인스턴스 경로가 유효하면 배치 하나를 draw 하나로 그립니다.

```mermaid
flowchart TD
    A["Engine::recordFrame"] --> B["카메라 행렬과 프러스텀 계산"]
    B --> C["Renderer::cull - 화면에 보이는 SceneProxy만 DrawList에 담기"]
    C --> D{"instancing이 켜져 있나?"}
    D -->|"yes"| E["buildBatches - 같은 메시·재질·파이프라인끼리 Batch로 묶기"]
    D -->|"no"| F["배치 없음 - 오브젝트마다 draw"]
    E --> G["FrameContext 구성 - 환경 설정, 조명, DrawList, BatchList"]
    F --> G
    G --> H["Renderer::record"]
    H --> I["RenderGraph에 패스 선언"]
    I --> J["ShadowPass - 빛 시점 깊이를 shadow map에 기록"]
    J --> K["EnvironmentPass sky - 배경 하늘 그리기"]
    K --> L["ScenePass - 그림자, 재질, 조명을 적용해 오브젝트 그리기"]
    L --> M["EnvironmentPass grid - 기준면 그리드 그리기"]
    M --> N["CopyPass - offscreen 색을 swapchain으로 복사"]
    N --> O["FrameLoop submit -> present"]
```

모든 패스가 항상 실행되는 것은 아닙니다.

- `shadow`가 꺼져 있으면 `ShadowPass`를 선언하지 않습니다.
- `skybox` 모드가 `Off`이면 sky 패스를 선언하지 않습니다 (`procedural`·`cubemap`은 같은 sky 패스를 씁니다).
- `grid`가 꺼져 있으면 grid 패스를 선언하지 않습니다.
- `multipass`가 꺼져 있으면 offscreen 대신 swapchain 이미지에 바로 그리고 `CopyPass`를 쓰지 않습니다.

기본 설정에서는 `shadow → sky → scene → grid → copy` 다섯 패스가 실행됩니다.
세부 실행 순서는 [rendering.md](../03-pipeline/rendering.md)에, 각 패스 내부는 [passes/](../03-pipeline/passes/) 폴더에 정리되어 있습니다.

### 5.3 렌더 그래프: 패스 순서를 코드가 정하게 하기

Phase 4 이전에는 "지금 어떤 패스를 어떤 순서로 그릴지"를 `Renderer::record`가 직접 코드로 정했습니다.
패스가 하나일 때는 문제가 없었지만, 그림자·하늘·씬·그리드·복사처럼 패스가 늘어나면 중간 이미지를 언제 어떤 상태로 바꿔야 하는지 실수하기 쉬웠습니다.

`RenderGraph`는 이 문제를 해결합니다.
패스를 추가할 때 "이 패스는 어떤 자원을 읽고, 어떤 자원을 쓰는지"를 먼저 선언하면, `RenderGraph::compile()`이 다음을 계산합니다.

1. 패스 실행 순서를 의존성에 맞게 정렬합니다.
2. 같은 의존성이면 선언한 순서를 유지해서 결과가 매번 같게 만듭니다.
3. 각 패스 앞에 필요한 이미지 배리어를 계획합니다.
4. transient 이미지가 언제 만들어지고 언제 풀에 돌아가는지 계산합니다.
5. 순환 의존성, 생산자 없는 읽기, 중복 쓰기 같은 실수를 명시적인 오류로 거부합니다.

`TransientPool`은 매 프레임 새 이미지를 만들지 않고, 형식·크기·용도가 같은 이미지를 재사용합니다.
이 덕분에 멀티패스를 켜도 프레임마다 이미지가 새로 생기지 않고, 300프레임을 돌려도 transient 메모리가 늘어나지 않습니다.

그래프에 문제가 생기면 `Renderer`는 오류를 로그로 남기고, 예전처럼 `ScenePass`만 직접 기록하는 단순 경로로 폴백합니다.
구현 세부는 [render-graph.md](../03-pipeline/render-graph.md)와 [Renderer 컴포넌트 설계](../02-components/renderer.md)를 참고하세요.

### 5.4 하늘과 그리드: 화면의 방향과 크기를 알려 주기

3D 장면은 배경이 단색이면 어디가 위인지, 한 칸이 몇 미터인지 알기 어렵습니다.
그래서 Phase 4는 절차적 하늘과 셰이더 그리드를 추가했습니다.

`EnvironmentPass`는 두 가지 일을 합니다.

- **Sky**: 화면 전체를 덮는 삼각형을 그리고, 각 픽셀의 방향을 역투영 행렬로 되돌려 절차적 하늘 그라디언트를 칠하거나 pre-filtered environment cubemap을 샘플링합니다 (`--skybox procedural|cubemap|off`, 기본 `cubemap`).
- **Grid**: 카메라 광선과 바닥면의 교점을 셰이더에서 계산해 minor/major 선, X/Z 축 색, 원점 표시, 거리 페이드를 그립니다.

하늘과 그리드는 `dark`, `neutral`, `scientific` 세 가지 프리셋을 가집니다.
실행 중에는 `1`로 그리드, `2`로 skybox 모드, `3`으로 프리셋을, `4`로 볼륨 전송 함수 프리셋(7종, 6-C3)을 바꿀 수 있고, `Home`은 장면 전체가 보이게 카메라를 맞추고, `R`은 시작 카메라 자세와 속도 배율로 되돌립니다.
`--ibl on|off`(기본 `on`)로 정적 환경 맵 기반 IBL을 끄면 cubemap 스카이박스는 절차적 하늘로 폴백하고 재질의 IBL 기여는 0이 됩니다.

기본 데모에는 바닥면이 하나 있습니다.
바닥면은 `Y=0`에 있고, 그리드 평면은 바닥면보다 살짝 위인 `Y=+0.02`에 있어서 그리드 선이 바닥에 묻히지 않고 화면에 보입니다.
바닥면은 그림자를 받기만 하고 그림자 맵을 만들지 않도록 `castsShadow=false`로 두어, 거대한 바닥면이 그림자 맵의 경계를 불필요하게 키우지 않게 했습니다.

sky·grid 파이프라인, uniform, 그래프 배리어는 [environment-pass.md](../03-pipeline/passes/environment-pass.md)에서 자세히 다룹니다.

### 5.5 재질과 조명: 표면과 빛을 데이터로 다루기

#### 재질

Phase 4의 재질은 다음 값을 가집니다.

- base color factor: 텍스처가 없거나 텍스처와 곱해질 기본 색
- base color texture: 표면의 기본 색을 담은 텍스처
- metallic: 금속성 정도
- roughness: 표면이 얼마나 거친지

재질 값은 파이프라인을 새로 만들지 않습니다.
파이프라인은 "단위 삼각형인지, 인덱스 메시인지, 일반 경로인지, 인스턴스 경로인지, 색 부착물 형식이 무엇인지" 같은 상태만으로 캐시하고, metallic·roughness·base color는 push constant로 draw마다 넘깁니다.

#### 조명 계산

`scene.frag`는 Lambert 확산과 GGX 거친 표면 반사를 사용합니다.

- Lambert 확산: 표면이 빛을 받는 각도에 따라 밝아지고, metallic이 1에 가까우면 확산 반사가 줄어듭니다.
- GGX: roughness가 작을수록 반사광이 좁고 날카롭게 보이고, roughness가 클수록 넓고 부드럽게 퍼집니다.
- ambient: 모든 표면에 더해지는 최소한의 주변광입니다.
- IBL: 고정 환경 큐브맵의 irradiance로 확산 환경광을, pre-filtered cubemap과 BRDF LUT로 시점 의존 반사를 계산합니다 (5-D1, 5-D2). 표면·카메라 월드 위치와 노멀에서 `V`와 `R = reflect(-V, N)`를 매 프레임 계산하므로 카메라는 움직일 때 금속 반사가 정적 큐브맵을 다시 굽지 않고 따라갑니다.

현재는 방향광 하나, 상수 ambient, 정적 환경 맵 IBL이 있고, 출력 톤매핑은 Phase 5-D4의 HDR bloom·ACES tonemap 후처리가 담당합니다. 점광·스폿광·CSM·동적 환경 맵은 아직 없습니다.
`--lighting off`를 주면 직접광 색을 0으로 만들어 ambient와 IBL만 남깁니다.
`--ibl off`는 IBL 기여를 0으로 만들고, `--skybox procedural`은 배경만 절차적 하늘로 두고 재질의 IBL 반사는 유지합니다.

재질 1개와 8개, 조명 on/off 비교는 [phase4-b4.md](../../benchmarks/phase4/phase4-b4.md)에 있고, descriptor set·push constant·파이프라인 캐시는 [scene-pass.md](../03-pipeline/passes/scene-pass.md)에 정리되어 있습니다.

### 5.6 그림자: 빛 시점에서 한 번 더 그리기

그림자는 두 단계로 만듭니다.

1. `ShadowPass`가 빛의 방향에서 장면을 깊이 전용으로 한 번 그립니다. 이 결과가 그림자 맵입니다.
2. `ScenePass`가 본 패스를 그릴 때, 각 픽셀의 월드 위치를 빛 공간으로 바꿔 그림자 맵의 깊이와 비교합니다.

그림자 맵의 기본 설정은 다음과 같습니다.

- 해상도: 2048×2048
- 형식: `D32_SFLOAT_S8_UINT`
- 메모리: 32 MiB
- 필터: 3×3 PCF
- 바이어스: 상수 1.230, 기울기 1.750, 최대 0, 노멀 오프셋 0.001

그림자 맵은 씬 전체의 월드 경계 상자에 빛 방향을 맞춰 직교 투영으로 만듭니다.
`castsShadow=false`인 오브젝트는 그림자 맵에 그리지 않고, 그림자 맵 경계 계산에서도 제외합니다.
바닥면이 대표적인 예입니다.

그림자가 생기지 않아야 할 곳에 어두운 자국이 생기지 않도록, `scene.frag`는 그림자 맵의 깊이 범위를 벗어난 샘플을 "그림자 없음"으로 처리합니다.
그림자 해상도·PCF·bias 비교는 [phase4-c4.md](../../benchmarks/phase4/phase4-c4.md)에 있고, 행렬·텍셀 스냅·그림자 패스 배리어는 [shadow-pass.md](../03-pipeline/passes/shadow-pass.md)에 있습니다.

### 5.7 멀티패스와 offscreen: 한 번 더 거쳐서 그리기

`--multipass on`이면 씬을 swapchain 이미지에 바로 그리지 않고, transient offscreen 이미지에 먼저 그린 뒤 `CopyPass`로 swapchain 이미지에 복사합니다.
이 경로는 렌더 그래프가 실제로 여러 패스를 연결하는지 확인하는 기준 경로이기도 합니다.

WSLg dzn 드라이버에서는 `B8G8R8A8_SRGB` 일반 이미지를 offscreen 색 부착물로 쓰면 장치 손실이 나는 문제가 있었습니다.
그래서 offscreen 색 부착물은 같은 U/SRGB 성질을 가진 RGBA 형식을 쓰고, 셰이더와 clear 색에서 R/B를 맞바꿔 raw copy 결과가 BGRA swapchain에 올바르게 보이도록 했습니다.
또한 dzn에서 렌더 루프 중 인스턴스 버퍼를 새로 할당할 때도 장치 손실이 생겨서, 인스턴싱이 켜져 있으면 첫 프레임 전에 인스턴스 슬롯을 미리 잡아 둡니다.

자세한 조사는 [issues/0002](../../issues/0002-dzn-b8g8r8a8srgb-offscreen-device-lost.md)에 있습니다.
기본 데모는 `multipass`가 기본으로 켜져 있고, 형식 선택·채널 스왑·배리어는 [copy-pass.md](../03-pipeline/passes/copy-pass.md)에서 다룹니다.

### 5.8 배칭과 인스턴싱: 10만 draw를 1 draw로 줄이기

#### 왜 묶나

오브젝트가 10만 개면 예전에는 draw 호출도 10만 번 가까이 기록해야 했습니다.
오브젝트마다 push constant를 바꾸고 draw를 부르는 CPU 작업이 커서, GPU가 놀고 있어도 CPU가 병목이 됩니다.

같은 메시와 같은 재질을 쓰는 오브젝트는 한 번에 그릴 수 있습니다.
이때 배치 키는 **메시 + 재질 + 파이프라인 상태 + 공간**입니다.
색은 배치 키에 넣지 않고 인스턴스 데이터로 넘기므로, 같은 메시라도 색만 다른 오브젝트는 한 배치에 묶입니다.

#### 배치 목록 만들기

`BatchList`는 컬링을 마친 visible 목록을 입력으로 받아 두 번 훑습니다.

1. 첫 번째 훑기에서 배치를 만들고, 오브젝트마다 어느 배치에 속하는지 기록합니다.
2. 두 번째 훑기에서 각 배치의 인스턴스 배열을 채웁니다.

배치 순서는 첫 등장 순서이고, 배치 안의 인스턴스 순서는 월드 순서입니다.
그래서 같은 입력이면 항상 같은 순서로 그려지고, 컬링 결과가 바뀌지 않습니다.

`InstanceData`는 80바이트입니다.
변환 행렬 `Mat4`가 64바이트, 색 `Vec4`가 16바이트입니다.

#### 인스턴스 데이터를 GPU로 올리기

`InstanceUploader`는 프레임 레인마다 슬롯을 하나씩 두고, 슬롯 버퍼를 host-visible·host-coherent 메모리로 한 번 매핑해 둡니다.
프레임마다 새 버퍼를 만들지 않고, 이번 프레임의 인스턴스 배열을 해당 슬롯에 `memcpy`만 합니다.
슬롯은 `frameIndex`로 정해지고, 그 레인의 이전 제출이 fence로 끝난 뒤에만 다시 쓰므로 in-flight 프레임과 겹치지 않습니다.
버퍼 capacity가 부족할 때만 2의 거듭제곱으로 키웁니다.
워밍업 뒤에는 할당 횟수가 늘어나지 않아야 합니다.

#### 셰이더에 연결하기

일반 경로는 정점 버퍼 binding 0에 메시 정점을 두고, 변환과 색을 push constant로 넘깁니다.
인스턴스 경로는 정점 버퍼 binding 0에 메시 정점을 두고, binding 1에 인스턴스 버퍼를 둡니다.

인스턴스 버퍼의 각 인스턴스는 80바이트이고, 셰이더 입력 location 3~6에 변환 행렬의 네 열, location 7에 색이 연결됩니다.
파이프라인의 vertex layout에서 binding 1은 `VertexInputRate::Instance`로 설정되어, 정점마다가 아니라 인스턴스마다 다음 데이터로 넘어갑니다.

그래서 draw 한 번에 `instanceCount`와 `firstInstance`를 넘기면, GPU가 인스턴스마다 다른 변환과 색으로 같은 메시를 그립니다.

#### 기본 경로와 폴백

샌드박스는 `instancing`이 기본으로 켜져 있고, `BatchList`와 인스턴스 업로드가 유효하면 `ScenePass`가 자동으로 인스턴스 경로를 선택합니다.
`--instancing off`는 같은 빌드에서 일반 경로와 비교하기 위한 스위치이고, 인스턴스 업로드가 실패하거나 배치 목록이 없을 때도 일반 경로로 폴백합니다.

10만 인스턴스 비교 결과는 [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md)에 있습니다.
그림자를 끈 상태에서 draw가 98,910개에서 1개로 줄었고, `cpu record`와 `gpu frame`도 함께 줄었습니다.
다만 그림자를 켜면 그림자 패스가 아직 오브젝트마다 draw를 기록하므로, 그 부분이 다음 최적화 대상입니다.
배칭·업로드의 구현 순서는 [batching-instancing.md](../03-pipeline/batching-instancing.md)에 있습니다.

### 5.9 카메라와 입력

기본 카메라는 Free Fly 방식입니다.

- `WASD`: 시선 방향과 오른쪽 방향으로 이동
- `Space` / `Shift`: 카메라의 up 축 기준으로 상승·하강
- 우클릭 드래그: 시선 회전
- 중클릭 드래그: 팬
- 휠: 돌리 이동
- 우클릭 + 휠: 이동 속도 배율 조절
- `C` / `Esc`: 커서 캡처 / 해제
- 좌클릭: 오브젝트 선택
- `1`, `2`, `3`, `4`, `Home`, `R`: 환경 토글, 프리셋 순환, 볼륨 전송 함수 순환(6-B3·6-C3), 프레이밍, 초기화

카메라 이동은 `CameraController`가 처리하고, 환경 단축키는 `Engine::handleEnvironmentKeys`가 카메라 입력과 분리해서 처리합니다.
플랫폼 입력 매핑과 업데이트 순서는 [camera-and-input.md](../03-pipeline/camera-and-input.md)에 정리되어 있습니다.

### 5.10 Phase 5 확장: 바인드리스·IBL·HDR 후처리·간접/컴퓨트

Phase 5에서는 Phase 4의 기본 렌더 경로 위에 다음 기능이 추가되었습니다.

- **bindless 재질·텍스처**: set 1의 고정 크기 texture/material 배열과 `BindlessHeap`, per-texture fallback 경로를 추가했습니다 (5-A).
- **간접 draw와 GPU 컬링**: CPU 간접 인수 경로(5-B), GPU compute로 컬링·compaction하는 경로(5-C4), 구간별 다중 간접과 `IndirectObjectRecord` 경로(5-C5), 32,768 소스 청크와 64-lane workgroup 병렬화(5-C6)를 추가했습니다. 모두 기본값은 `off`인 opt-in입니다.
- **비동기 compute·transfer 큐**: 전용 queue family가 있으면 compute·transfer 제출을 분리하고, 없으면 graphics queue로 폴백합니다 (5-C1/C2).
- **GPU IBL**: `IBLProbe`가 persistent cubemap/BRDF 자원을 소유하고, 첫 프레임 그래프의 compute 패스가 irradiance·prefiltered·BRDF LUT를 1회 생성합니다 (5-D1~D3).
- **HDR 후처리**: `PostProcessPass`가 `hdrScene`에 대한 bloom 추출·blur·ACES tonemap을 수행하고, 후처리 off이면 기존 `CopyPass`/직접 그리기 경로를 유지합니다 (5-D4).
- **측정·수명 검증**: `FrameSummary`/벤치마크 로그/JSON에 compute·IBL·후처리·간접 슬롯 지표가 추가되고, 300프레임 `ResourceSnapshot` stress가 IBL·후처리·bindless·indirect 자원을 포함합니다 (5-D5/D6).

세부 구조는 [Renderer 컴포넌트 문서](../02-components/renderer.md)의 5-C3~5-D4 절과
[phase5-d6.md](../../benchmarks/phase5/phase5-d6.md)에 정리되어 있습니다.

---

## 6. 코드를 읽을 때 추천 순서

| 순서 | 파일 | 이유 |
|---|---|---|
| 1 | [batch_list.hpp](../../../src/nxt/renderer/scene/batch_list.hpp) | 배치 키와 인스턴스 데이터가 무엇인지 먼저 이해합니다. |
| 2 | [instance_upload.hpp](../../../src/nxt/renderer/upload/instance_upload.hpp) | 인스턴스 데이터가 GPU로 어떻게 올라가는지 봅니다. |
| 3 | [scene_pass.hpp](../../../src/nxt/renderer/passes/scene/scene_pass.hpp) | 일반 경로와 인스턴스 경로가 draw를 어떻게 기록하는지 봅니다. |
| 4 | [renderer_graph.cpp](../../../src/nxt/renderer/graph/renderer_graph.cpp) | 인스턴스 업로드, 그래프 구성, 패스 기록을 봅니다. |
| 5 | [render_graph.hpp](../../../src/nxt/renderer/graph/render_graph.hpp) | 패스 선언과 컴파일 규칙을 봅니다. |
| 6 | [shadow_pass.cpp](../../../src/nxt/renderer/passes/shadow/shadow_pass.cpp) | 그림자 패스가 깊이를 어떻게 기록하는지 봅니다. |
| 7 | [environment_pass.cpp](../../../src/nxt/renderer/passes/environment/environment_pass.cpp) | 하늘과 그리드 패스를 봅니다. |
| 8 | [shaders/scene/scene.frag](../../../shaders/scene/scene.frag) | Lambert + GGX와 그림자 샘플링을 봅니다. |
| 9 | [shaders/scene/scene_instanced.vert](../../../shaders/scene/scene_instanced.vert) | 인스턴스 속성이 정점 셰이더에 어떻게 들어오는지 봅니다. |
| 10 | [engine.cpp](../../../src/nxt/engine/engine.cpp) | 프레임마다 컬링, 배치, FrameContext가 어떻게 이어지는지 봅니다. |

---

## 7. 직접 실행해 보기

```bash
# 기본 3D 데모 씬 (콘텐츠 8개 + 바닥면, multipass/shadow/lighting/instancing 기본 on)
./build/gcc/apps/sandbox/sandbox --log-level info

# 그림자 끄기/켜기 비교
./build/gcc/apps/sandbox/sandbox --shadow off --log-level info
./build/gcc/apps/sandbox/sandbox --shadow on --log-level info

# 인스턴싱 끄기/켜기 비교
./build/gcc/apps/sandbox/sandbox --instancing off --log-level info
./build/gcc/apps/sandbox/sandbox --instancing on --log-level info

# 재질 1개와 8개 비교
./build/gcc/apps/sandbox/sandbox --scene demo --materials 1 --log-level info
./build/gcc/apps/sandbox/sandbox --scene demo --materials 8 --log-level info

# 10만 인스턴스 벤치마크
./build/gcc/apps/sandbox/sandbox --benchmark --scene instances --instances 100000 \
  --instancing on --report-json /tmp/instances.json --log-level info

# 300프레임 수명 stress와 전환·종료 stress
./build/gcc/apps/sandbox/sandbox --stress --transitions 100 --log-level info
```

- `--objects 100000`은 Phase 1의 clip 공간 10만 삼각형 회귀 모드입니다. 3D 카메라가 적용되지 않는 비교 전용 월드이므로 헷갈리지 않도록 주의하세요.
- `--scene instances`는 World 공간에 같은 큐브를 대량 배치하는 인스턴싱 측정 월드입니다.
- `--scene shadow-fixture`는 그림자 bias와 PCF를 확인하는 절차적 씬입니다.

---

## 8. 현재 한계

- 조명은 방향광 하나, 상수 ambient, 정적 환경 맵 IBL을 씁니다. 동적 환경 맵·점광·스폿광·CSM은 아직 없습니다.

- HDR bloom·ACES tonemap 후처리(5-D4)는 구현됐지만 FXAA·TAA 등 안티앨리어싱은 아직 없습니다.

- 그림자 패스는 아직 오브젝트마다 draw를 기록합니다. 본 패스는 인스턴싱·간접 경로로 줄였지만, 10만 캐스터 그림자에서는 그림자 패스가 주요 병목으로 남아 있습니다.

- 인스턴스 업로드 `memcpy` 비용은 별도로 분리해 계측하지 않고 `batch` 구간과 업로드 바이트로 관찰합니다.

- WSLg dzn에서는 immediate present가 지원되지 않아 FIFO로 폴백되고, offscreen RGBA 형식 회피와 인스턴스 슬롯 사전 할당이 필요합니다.

- GPU 컬링·다중 간접·비동기 compute·전용 transfer는 opt-in이며, GPU 컬링/다중 간접 슬롯은 4레인 기준 약 182MiB를 사용합니다.

- 상세한 부채는 [phase5-d6.md](../../benchmarks/phase5/phase5-d6.md) §6과 [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md) §6에 정리되어 있습니다.

---

## 9. 더 읽을 문서

- [renderer.md](../02-components/renderer.md) — Renderer, RenderGraph, ScenePass, EnvironmentPass, ShadowPass, BatchList, InstanceUploader의 설계

- [rhi.md](../02-components/rhi.md) — RHI, 정점 입력, 인스턴스 step rate, 장치 손실/OOM 정책

- [rendering.md](../03-pipeline/rendering.md) — 한 프레임의 렌더링 순서

- [render-graph.md](../03-pipeline/render-graph.md) — RenderGraph 적용 상세

- [passes/](../03-pipeline/passes/) — ScenePass·ShadowPass·EnvironmentPass·CopyPass 상세

- [batching-instancing.md](../03-pipeline/batching-instancing.md) — 배칭과 인스턴싱 시퀀스

- [phase4.md](../../roadmap/phase4.md) — Phase 4 전체 계약과 완료 조건

- [phase4-baseline.md](../../benchmarks/phase4/phase4-baseline.md) — 10만 오브젝트와 토글별 측정 결과

- [phase4-b4.md](../../benchmarks/phase4/phase4-b4.md) — 재질·조명 비용

- [phase4-c4.md](../../benchmarks/phase4/phase4-c4.md) — 그림자 품질·비용

- [phase4-maintenance.md](../../benchmarks/phase4/phase4-maintenance.md) — 유지보수 게이트, 부채, 장치 손실/OOM 정책

---

## 10. 코드 위치

| 목적 | 경로 |
|---|---|
| 엔진 진입점 | `apps/sandbox/main.cpp` |
| 엔진 핵심 | `src/nxt/engine/engine.cpp`, `engine.hpp`, `engine_input.cpp` |
| 엔진 서브시스템 | `src/nxt/engine/frame/`, `features/`, `benchmark/`, `scene/` |
| 렌더러 | `src/nxt/renderer/renderer.cpp`, `renderer.hpp`, `graph/renderer_graph.cpp` |
| IBL 환경 맵·descriptor | `src/nxt/renderer/ibl/` |
| 텍스처 업로드·registry | `src/nxt/renderer/texture/` |
| 잡 시스템 | `src/nxt/core/jobs/` |
| 애셋 로딩 | `src/nxt/assets/` |
| RHI / Vulkan | `src/nxt/graphics/` |
| 플랫폼 | `src/nxt/platform/` |
