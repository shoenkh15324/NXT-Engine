# 메시 로딩 데이터 흐름

glTF 파일이 어떻게 읽혀서 화면에 그려지는지, 그리고 오류와 종료 시 어떻게 처리되는지 설명합니다.

이 문서는 2-A(메시 로딩)와 2-A7(오류·종료 검증)의 핵심 내용을 다룹니다.
로딩 worker·완료 이벤트·프레임 예산·씬 세대·취소의 시간 순서는 [03-pipeline/async-asset-loading.md](../03-pipeline/async-asset-loading.md)에서 다룹니다.

---

## 1. 전체 데이터 흐름

```mermaid
flowchart LR
    subgraph FS["파일 시스템 (platform)"]
        FS1[".gltf / .glb 읽기"]
    end
    subgraph Worker["비동기 로딩 (AsyncAssetLoader)"]
        W1["worker 스레드에서 glTF 파싱"]
        W2["CpuMesh 완성 이벤트 게시"]
    end
    subgraph Uploader["GPU 업로드 (engine AssetLoader)"]
        U1["이벤트를 pump()로 소비"]
        U2["staging → device-local 복사"]
    end
    subgraph Registry["메시 등록 (renderer/MeshRegistry)"]
        Reg1["GpuMesh + 핸들 보관"]
    end
    subgraph Draw["World 게시와 그리기"]
        D1["SceneProxy를 World에 게시"]
        D2["ScenePass가 draw"]
    end

    FS1 --> W1 --> W2 --> U1 --> U2 --> Reg1 --> D1 --> D2

    classDef fs fill:#e1f5fe,stroke:#01579b
    classDef worker fill:#fff3e0,stroke:#e65100
    classDef uploader fill:#ffebee,stroke:#b71c1c
    classDef registry fill:#e0f2f1,stroke:#004d40
    classDef draw fill:#fce4ec,stroke:#880e4f

    class FS1 fs
    class W1,W2 worker
    class U1,U2 uploader
    class Reg1 registry
    class D1,D2 draw
```

---

## 2. 단계별 상세

### 단계 1: 파일 읽기 (platform/filesystem)

- `.gltf` (JSON) 또는 `.glb` (바이너리) 파일을 읽습니다.
- `contentRoot` 기준 상대 경로로 파일을 찾습니다.
- 파일 크기 상한(`maxFileBytes`)을 검사합니다.
  초과하면 `FileTooLarge` 오류.

### 단계 2: glTF 파싱 (assets/gltf_loader)

- JSON을 파싱하거나 GLB 컨테이너를 검사합니다.
- 정점(POSITION), UV0(TEXCOORD_0) 속성을 추출합니다.
- 외부 버퍼(.bin 참조)가 있으면 추가로 읽습니다.
- 지원하지 않는 기능(TRIANGLE_STRIP, JOINTS_0, base color 외 재질 텍스처 등)은 `Unsupported*` 오류로 반환.
- `baseColorTexture` 참조는 메시 로딩을 실패시키지 않고, 같은 `AsyncAssetLoader`의 `requestTexture()`가 비동기로 이미지를 디코딩한다([texture-loading.md](texture-loading.md)).

### 단계 3: 비동기 로딩 (assets/AsyncAssetLoader)

- 파일 읽기와 파싱을 **별도 worker 스레드**에서 수행합니다.
- 메인 스레드는 `requestMesh()`를 호출하고 즉시 핸들을 받아 프레임을 계속 그립니다.
- 파싱이 끝나면 `MeshLoadCompleted` 이벤트를 이벤트 큐에 게시합니다.
- 메인 스레드의 `pump()`가 이벤트를 소비하고 `AssetManager`에 반영합니다.
- 텍스처는 같은 로더의 `requestTexture()`가 `TextureLoadCompleted`로 완료를 알립니다.

### 단계 4: 애셋 관리 (assets/AssetManager)

- 각 요청을 핸들로 식별하고 상태를 관리합니다.
  ```mermaid
  stateDiagram-v2
      [*] --> Queued
      Queued --> Loading : beginLoad()
      Loading --> CpuReady : complete()
      Loading --> Failed : fail()
      CpuReady --> [*] : unload()
      Failed --> [*] : unload()
  ```
- `CpuReady`인 경우 CPU 메시 메모리를 보관합니다.
- `unload()`로 메모리를 해제합니다.
- 2-A7에서 `liveRequests/cpuReady/cpuBytes` 보유량 카운터를 추가했습니다.

### 단계 5: GPU 업로드 (renderer/MeshUploader)

- `CpuMesh`를 `MeshUploadData`로 변환합니다.
- staging 버퍼에 데이터를 쓰고, device-local 버퍼로 복사합니다.
- fence로 GPU 완료를 기다립니다.
- 업로드 후 staging, command buffer, fence를 모두 파괴합니다.

### 단계 6: 메시 등록 (renderer/MeshRegistry)

- `GpuMesh`를 핸들과 함께 보관합니다.
- 핸들 고갈 시 `GpuMesh` 버퍼를 즉시 파괴합니다(누수 방지).
- 2-A7에서 `count/gpuBytes` 보유량 카운터를 추가했습니다.

### 단계 7: World 게시 (engine/Engine)

- World의 `SceneProxy`에 메시 핸들을 할당합니다.
- 다음 프레임부터 `draw` 호출에 사용됩니다.
- CPU 사본은 GPU 게시 직후 `unload()`로 해제합니다(2-A7 설계 결정).

---

## 3. 오류 처리 (2-A7)

실패해도 기존에 그려지던 씬은 유지됩니다.

| 오류 상황 | 처리 | 기존 씬 |
|---|---|---|
| 파일이 없음 | `file_not_found` 오류, `Failed` 상태 | 유지 |
| 손상된 JSON | `malformed_json` 오류, `Failed` 상태 | 유지 |
| 지원하지 않는 기능 | `unsupported_*` 오류, `Failed` 상태 | 유지 |
| 업로드 한도 초과 | `size_limit_exceeded` 오류, `Failed` 상태 | 유지 |
| GPU 업로드 실패 | `createMesh` 실패, `Failed` 상태 | 유지 |

실패 로그는 `handle/path/error/category/detail`을 모두 출력합니다.

---

## 4. 종료 시 자원 정리 (2-A7)

엔진 종료 시 모든 자원이 정리되었는지 assert와 로그로 검증합니다.

| 자원 | 보유량 카운터 | 종료 시 기대값 |
|---|---|---|
| CPU 요청 | `AssetManager.liveRequests` | 0 |
| CPU 메시 | `AssetManager.cpuReady` | 0 |
| CPU 바이트 | `AssetManager.cpuBytes` | 0 |
| GPU 메시 수 | `MeshRegistry.count` | 0 |
| GPU 바이트 | `MeshRegistry.gpuBytes` | 0 |

종료 순서:

```mermaid
flowchart TD
    A["1. AsyncAssetLoader::stop() → join()"] --> B["2. Engine: pendingMeshes_ unload()"]
    B --> C["3. AssetManager.stats() 0 assert·로그"]
    C --> D["4. Renderer::~Renderer(): MeshRegistry::clear()"]
    D --> E["count=0, gpuBytes=0 assert·로그"]

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,B,C,D,E step
```

---

## 5. 시간 계측

요청별로 다음 시간을 로그로 남겨 병목을 추적합니다.

| 지연 | 설명 |
|---|---|
| `queue` | 요청부터 파싱 시작까지 대기 시간 |
| `read` | 메인 파일 읽기 + 외부 버퍼 읽기 시간 |
| `parse` | 파일 읽기를 제외한 파싱 시간 |
| `publish` | 파싱 완료부터 메인 스레드 반영까지 |
| `requestToCpuReady` | 요청부터 CPU 준비 완료까지 전체 시간 |
| `upload` | GPU 업로드 시간 (fence 대기 포함) |
| `requestToGpuReady` | 요청부터 GPU 준비 완료까지 전체 시간 |

로그 예시:

```text
[INFO][Assets][Loaders] mesh load timing: handle=0 path=... queue=0.035ms read=0.030ms parse=0.071ms publish=0.134ms requestToCpuReady=0.336ms
[INFO][Assets][Loaders] mesh upload timing: handle=0 path=... staging=72B vertex=60B index=12B upload=0.542ms requestToGpuReady=0.933ms
```

---

## 6. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/assets/loading/asset_manager.hpp` | 요청 소유권, 보유량 카운터 |
| `src/nxt/assets/loading/async_asset_loader.hpp` | 비동기 메시·텍스처 로딩, join() 정리 |
| `src/nxt/assets/gltf/gltf_loader.hpp/.cpp` | glTF 로딩 orchestration, readNs/parseNs |
| `src/nxt/assets/gltf/gltf_container.cpp` · `gltf_validate.cpp` · `gltf_resolve.cpp` · `gltf_uri.cpp` | 컨테이너·검증·노드/메시 해석·URI 단계 (분할 구현) |
| `src/nxt/assets/gltf/gltf_loader_internal.hpp` | 분할 구현 파일 공유 내부 계약 (PRIVATE) |
| `src/nxt/assets/gltf/gltf_contract.hpp` | GltfError, 예산 상수 |
| `src/nxt/assets/types/cpu_mesh.hpp` | CpuMesh, byteSize() |
| `src/nxt/engine/engine.cpp` | 요청 메시, AssetLoader::pump, ~Engine |
| `src/nxt/renderer/mesh/mesh_upload.hpp/.cpp` | MeshUploader, GpuMesh |
| `src/nxt/renderer/mesh/mesh_registry.hpp/.cpp` | MeshRegistry, 보유량 카운터 |
| `src/nxt/renderer/renderer.cpp` | createMesh, ~Renderer |