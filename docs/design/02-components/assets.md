# 애셋 로딩 (Assets) 설계

애셋 로딩은 glTF 파일을 읽어 CPU 메시·이미지로 파싱하고, GPU에 올릴 준비를 하는 모듈입니다.

이 문서는 AssetManager, AsyncAssetLoader, glTF 로더, 데이터셋 파서의 책임을 설명합니다.
2-A(메시 로딩), 2-A7(오류·종료 검증), 2-B(비동기 텍스처 디코딩), 6-C1(데이터 포맷 파서·메타데이터)의 핵심 영역입니다.

---

## 1. 애셋 로딩이 필요한 이유

glTF 파일(.gltf 또는 .glb)을 읽어 화면에 그리려면 다음 과정이 필요합니다.

```mermaid
flowchart LR
    A["파일 읽기"] --> B["glTF 파싱"]
    B --> C["CPU 메시(CpuMesh) 생성"]
    C --> D["GPU 업로드"]
    D --> E["그리기"]

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,B,C,D,E step
```

이것을 메인 스레드에서 하면 프레임이 멈춥니다.
그래서 2-A6에서 비동기 로딩을 도입했고, 2-A7에서 오류와 종료를 검증했습니다.

---

## 2. 핵심 클래스

| 클래스 | 역할 | 파일 |
|---|---|---|
| **AssetManager** | CPU 메시·이미지 요청·완료·실패 상태 관리 | `src/nxt/assets/loading/asset_manager.hpp` |
| **AsyncAssetLoader** | 메시 파싱·텍스처 디코딩을 비동기로 수행하고 완료 이벤트 전달 | `src/nxt/assets/loading/async_asset_loader.hpp` |
| **gltf_loader** | glTF 파일 파싱, CpuMesh 생성 | `src/nxt/assets/gltf/gltf_loader.hpp/.cpp` |
| **CpuMesh** | 파싱된 CPU 메시 데이터 (정점, 인덱스, 경계) | `src/nxt/assets/types/cpu_mesh.hpp` |
| **GltfError** | 오류 분류 (파일 없음, 손상 JSON, 미지원 등) | `src/nxt/assets/gltf/gltf_contract.hpp` |
| **CpuImage** | 디코딩된 CPU 이미지 데이터 (RGBA8 픽셀) | `src/nxt/assets/types/cpu_image.hpp` |
| **TextureError** | 텍스처 디코딩·참조 오류 분류 | `src/nxt/assets/texture/texture_contract.hpp` |
| **dataset_contract / dataset_parser** | raw3·CSV 데이터셋 파싱, 메타데이터·상한·구조적 오류 계약 (6-C1) | `src/nxt/assets/dataset/dataset_contract.hpp`, `dataset_parser.hpp/.cpp` |
| **CpuDataset** | 파싱된 CPU 데이터셋(float32 x-fastest 샘플 + `DatasetMetadata`, 이동 전용) | `src/nxt/assets/types/cpu_dataset.hpp` |
| **DatasetError** | 데이터셋 오류 코드·단계·메시지 키·복구 가능 여부 | `src/nxt/assets/dataset/dataset_contract.hpp` |
| **generateIblProbeData** | 정적 환경 큐브맵·irradiance map·pre-filtered 밉 체인·BRDF LUT CPU 데이터를 절차적으로 생성 (5-D1). 5-D3부터 렌더러 업로드가 아니라 GPU 적분 셰이더(`shaders/ibl/*.comp`)와 같은 수식의 CPU 참조·테스트 기준이며, 환경 큐브맵에는 태양 성분이 없다. | `src/nxt/assets/ibl/ibl_probe_data.hpp/.cpp` |

---

## 3. AssetManager — 요청 소유권 관리

AssetManager는 각 메시·텍스처 요청을 **핸들(Handle)**로 식별하고, 상태를 관리합니다.

```mermaid
stateDiagram-v2
    [*] --> Queued
    Queued --> Loading : beginLoad()
    Loading --> CpuReady : complete()
    Loading --> Failed : fail()
    CpuReady --> [*] : unload()
    Failed --> [*] : unload()
```

### 주요 메서드

| 메서드 | 설명 |
|---|---|
| `request(path)` | 새 요청 등록, 핸들 반환, 상태 Queued |
| `beginLoad(handle)` | 상태를 Loading으로 변경 |
| `complete(handle, mesh)` | CpuReady로 완료, CPU 메시 소유 |
| `fail(handle, error)` | Failed로 완료, 오류 코드 기록 |
| `unload(handle)` | 요청 해제, 핸들 무효화, CPU 메시 메모리 해제 |
| `resolve(handle)` | CpuReady인 경우 CPU 메시 포인터 반환 |
| `state(handle)` | 현재 상태 반환 |
| `error(handle)` | Failed인 경우 오류 코드 반환 |
| `stats()` | liveRequests, cpuReady, cpuBytes, 텍스처·데이터셋 보유량 반환 (2-A7·2-B·6-C1 추가) |

### 2-A7 추가: 보유량 카운터

종료 시 모든 자원이 정리되었는지 검증하기 위해 다음 카운터를 추가했습니다.

- `liveRequests`: 살아 있는 메시 요청 수
- `cpuReady`: CpuReady 상태인 메시 수
- `cpuBytes`: CpuReady 메시가 차지하는 CPU 바이트 수
- `liveTextureRequests`: 살아 있는 텍스처 요청 수
- `cpuImages`: CpuReady 상태인 이미지 수
- `cpuImageBytes`: CpuReady 이미지가 차지하는 픽셀 바이트 수
- `liveDatasetRequests`: 살아 있는 데이터셋 요청 수 (6-C1)
- `cpuDatasets`: CpuReady 상태인 데이터셋 수 (6-C1)
- `cpuDatasetBytes`: CpuReady 데이터셋의 float32 샘플 바이트 수 (6-C1)

종료 시 메시·텍스처·데이터셋 관련 값이 모두 0이어야 합니다.

---

## 4. AsyncAssetLoader — 메시·텍스처·데이터셋 비동기 로딩

AsyncAssetLoader는 메시 파일 읽기·파싱, 텍스처 파일 읽기·디코딩, 데이터셋 파일 읽기·파싱을 **별도 worker 스레드**에서 수행합니다.
메시·텍스처·데이터셋은 각각 독립된 in-flight 카운터를 써서 한쪽이 다른 쪽을 굶기지 않습니다.
스케줄러의 잡 큐·이벤트 큐 용량은 세 종류의 in-flight 한도 합(기본 8+8+8=24)에 맞춰 3배 이상으로 잡습니다.

```mermaid
sequenceDiagram
    participant Main as 메인 스레드
    participant Worker as 워커 스레드
    Main->>Worker: requestMesh()/requestTexture() - 핸들 즉시 반환, 대기 안 함
    Worker->>Worker: 메시 파일 읽기 + glTF 파싱 / 텍스처 파일 읽기 + 이미지 디코딩
    Worker-->>Main: MeshLoadCompleted / TextureLoadCompleted (pump()에서 소비)
    Main->>Worker: stop() - 새 요청 거부
    Main->>Worker: join() - worker 종료 대기, 미완료 결과 폐기
```

### 2-A7 추가: join() 정리

`join()`은 worker가 끝난 뒤 다음을 수행합니다.

- `pendingMeshes_`/`pendingTextures_`/`pendingDatasets_`(미완료 요청 목록) 비우기
- `meshInFlight_`/`textureInFlight_`/`datasetInFlight_`를 0으로 리셋
- 완료 이벤트 큐 drain
- discarded(폐기된 요청 수), drained(소비된 이벤트 수), wait 시간 로그
- 종료 중 실패한 로드는 `discarding failed load`로 원인 로그

### 텍스처 요청과 예약 핸들

`Engine::requestTexture()`는 `Renderer::reserveTexture()`로 GPU 핸들 슬롯을 먼저 예약하고 `AsyncAssetLoader::requestTexture()`에 디코딩을 맡깁니다.
디코딩이 끝나면 `AssetLoader::pump()`가 `Renderer::fillTexture()`로 같은 슬롯을 채웁니다.
실패하면 예약 슬롯을 파괴하고 `SceneProxy`의 핸들은 stale이 되어 1x1 흰색 fallback을 유지합니다.

---

## 5. glTF 로더 — 파일 읽기와 파싱

glTF 파일을 읽고 CpuMesh로 변환합니다.

### 지원하는 포맷
- `.gltf`: JSON 텍스트 형태
- `.glb`: 바이너리 컨테이너 형태

### 지원하는 기능
- 위치(POSITION), UV0(TEXCOORD_0), 노멀(NORMAL) 정점 속성
- 인덱스 버퍼(인덱스 draw) 및 비인덱스 draw
- bin 파일 참조)

`baseColorTexture` 참조는 메시 파싱을 실패시키지 않습니다.
메시에는 이미지 참조만 남기고, 별도 비동기 텍스처 요청이 `gltf_texture`와 `image_decoder`를 통해 PNG/JPEG를 RGBA8로 디코딩합니다.
상세 계약은 [texture-contract.md](../../assets/texture-contract.md)에 있습니다.

### 오류 분류 (GltfError)

| 오류 | 범주 | 의미 |
|---|---|---|
| `file_not_found` | io | 파일이 없음 |
| `file_unreadable` | io | 파일을 읽을 수 없음 |
| `file_too_large` | io | 파일 크기 상한 초과 |
| `malformed_json` | schema | JSON 문법 오류 |
| `malformed_container` | container | GLB magic/길이 오류 |
| `accessor_out_of_range` | data | accessor가 bufferView를 벗어남 |
| `unsupported_primitive_mode` | unsupported | TRIANGLES 외 모드 |
| `unsupported_attribute` | unsupported | 지원하지 않는 속성 (JOINTS_0 등) |
| `unsupported_extension` | unsupported | 필수 확장 미지원 |
| `unsupported_component_type` | unsupported | uint8 인덱스 등 |
| `unsupported_format` | unsupported | .obj 등 미지원 확장자 |
| `unsupported_material_feature` | unsupported | baseColorTexture 외 재질 기능 |
| `size_limit_exceeded` | budget | 정점 수 상한 초과 |

### 2-A7 추가: 시간 계측

`GltfLoadResult`에 다음 필드를 추가했습니다.

- `readNs`: 메인 파일 읽기 + 외부 버퍼 읽기 시간 (나노초)
- `parseNs`: 파일 읽기를 제외한 파싱 시간 (나노초)

이를 통해 병목이 파일 읽기인지 파싱인지 추적할 수 있습니다.

---

## 6. 데이터셋 파서 — raw3/CSV와 메타데이터 (6-C1)

`dataset_parser`는 ASCII 헤더(`nxt-dataset 1`, `key=value` 지시자)와 페이로드로 된 단일 파일을 읽어
`CpuDataset`(x-fastest float32 샘플)과 `DatasetMetadata`(차원, 스칼라 타입, 채널, 범위, 복셀 간격, 단위,
축·좌표계, 권장 전송 함수, 파일 크기·FNV-1a 64 해시)로 변환합니다.

- 형식: `.raw`(raw3 리틀엔디언), `.csv`(`H*D`행 × `W`열)
- 지원 스칼라: `uint8`, `uint16`, `int16`, `float32`
- 상한: 파일 64MiB, 축 1024, 복셀 16,777,216, 디코딩 64MiB, 헤더 1024B/16줄
- 실패는 부분 성공 없이 첫 `DatasetError` 하나로 보고하고, 상세 문자열은 결과·로그의 `detail`에 남깁니다.
- 같은 바이트 입력은 항상 같은 메타데이터·샘플과 해시를 만듭니다.
- 계약과 fixture 목록은 [dataset-contract.md](../../assets/dataset-contract.md)에 있습니다.

비동기 경로는 `Engine::requestDataset()` → `AssetLoader` → `AsyncAssetLoader::requestDataset()`으로 연결합니다.
데이터셋 요청은 App 소유·세대 0이며, worker는 `loadDatasetFile(path)`를 호출하고
`DatasetLoadCompleted{handle, error, sceneGeneration}` 이벤트만 게시합니다. `AssetLoader::pump()`가 이를 소비해
`CpuReady`/`Failed`를 반영하고, unload 뒤 도착한 완료는 stale로 폐기합니다.

## 6.1 중립 데이터 상태·파라미터·참조 (6-C5)

- `DatasetService`가 `request/replace/cancel/snapshot/activeSnapshot` 의미 API와 기존 상태 전이 API를
  함께 제공합니다. `DatasetStatus`의 상태·단계·진행률·바이트·오류는 로그·JSON·헤드리스에서 같은 코드로 읽습니다.
- `data_parameter.hpp/.cpp`가 정규화·TF/컬러맵 참조·볼륨 해상도·ray march·density/absorption/scattering·
  클리핑·샘플링 품질의 중립 descriptor, 값 타입, 범위, 기본값, 적용 분류, 직렬화 키, 검증 규칙과
  `DataParameterState`·`DataParameterProvider`를 제공합니다. 데이터 계층은 Editor/UI 타입을 참조하지 않습니다.
- `dataset_reference.hpp/.cpp`가 7-A9 프로젝트 저장용 `DatasetReference`(경로·해시·메타데이터 요약)와
  `PresetReference`(key·출처·파라미터 해시) 스키마를 제공합니다.
- 적용 분류와 7-A7/7-D/8-C 확장점은 [data-parameters.md](../03-pipeline/data-parameters.md)와
  [dataset-contract.md](../../assets/dataset-contract.md) §11~§13에 정리했습니다.

## 7. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/assets/loading/asset_manager.hpp` | AssetManager 선언·구현 (헤더 전용) |
| `src/nxt/assets/loading/async_asset_loader.hpp` | AsyncAssetLoader 선언 |
| `src/nxt/assets/loading/async_asset_loader.cpp` | AsyncAssetLoader 구현 (메시·텍스처) |
| `src/nxt/assets/gltf/gltf_loader.hpp` | glTF 로더 공개 API 선언 |
| `src/nxt/assets/gltf/gltf_loader.cpp` | glTF 로딩 단계 orchestration |
| `src/nxt/assets/gltf/gltf_loader_internal.hpp` | 분할 구현 파일끼리 공유하는 내부 단계 계약 (PRIVATE) |
| `src/nxt/assets/gltf/gltf_container.cpp` · `gltf_validate.cpp` · `gltf_resolve.cpp` · `gltf_uri.cpp` | glTF 컨테이너 파싱, 검증, 노드·메시 해석, URI 처리 |
| `src/nxt/assets/gltf/gltf_contract.hpp` | GltfError, 예산 상수 등 계약 |
| `src/nxt/assets/gltf/gltf_texture.hpp/.cpp` | glTF base color 이미지 참조 해석 |
| `src/nxt/assets/image/image_decoder.hpp/.cpp` | PNG/JPEG → RGBA8 디코딩 |
| `src/nxt/assets/texture/texture_contract.hpp` | TextureError, 크기·색 공간·sampler 계약 |
| `src/nxt/assets/types/cpu_mesh.hpp` | CpuMesh 선언 |
| `src/nxt/assets/types/cpu_image.hpp` | CpuImage 선언 |
| `src/nxt/assets/dataset/dataset_contract.hpp` | DatasetFormat·ScalarType·Error·Limits·Metadata 계약 (6-C1) |
| `src/nxt/assets/dataset/dataset_parser.hpp/.cpp` | raw3·CSV 파서와 파일 로더 (6-C1) |
| `src/nxt/assets/dataset/dataset_service.hpp/.cpp` | DatasetId·상태 전이·request/replace/cancel·스냅숏 (6-C2, 6-C5 의미 API) |
| `src/nxt/assets/dataset/dataset_volume_mapping.hpp/.cpp` | 스칼라 정규화·정육면체 볼륨 매핑 (6-C2) |
| `src/nxt/assets/dataset/data_parameter.hpp/.cpp` | 중립 DataParameter descriptor·상태·검증·직렬화·provider (6-C5) |
| `src/nxt/assets/dataset/dataset_reference.hpp/.cpp` | 프로젝트 DatasetReference·PresetReference 스키마 (6-C5) |
| `src/nxt/assets/types/cpu_dataset.hpp` | CpuDataset 선언 (6-C1) |
| `src/nxt/assets/ibl/ibl_probe_data.hpp/.cpp` | irradiance·pre-filtered cubemap·BRDF LUT CPU 데이터 생성자 (5-D1, 5-D3부터는 GPU IBL 패스 계약의 CPU 참조 구현) |