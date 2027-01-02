# 비동기 에셋 로딩·업로드 시퀀스

이 문서는 glTF 메시·텍스처·데이터셋 요청이 로딩 worker에서 파싱·디코딩되고, 메인 스레드의 프레임 경계에서 완료 반영·GPU 업로드·World 게시로 이어지는 **시간 순서와 스레드 경계**를 설명합니다.
데이터셋은 6-C1에서 CPU 완료 반영까지 연결하며, GPU 볼륨 업로드·교체는 6-C2에서 이 경로의 `pump()` 예산에 추가합니다.

파일이 어떤 형식으로 변환되는지는 [04-data-flow/mesh-loading.md](../04-data-flow/mesh-loading.md)와 [04-data-flow/texture-loading.md](../04-data-flow/texture-loading.md)에서 다룹니다.
이 문서는 "언제, 어느 스레드가, 어떤 수명으로 처리하는가"에 집중합니다.
비동기 업로드가 bindless 텍스처 인덱스·간접 버퍼와 어떻게 연계되는지는 [../02-components/bindless-indirect.md](../02-components/bindless-indirect.md) §3.3, §4를 참고하세요.

---

## 1. 참여 객체와 스레드

```mermaid
flowchart TB
    subgraph Main["메인 스레드"]
        EL["AssetLoader::pump()"]
        AM["AssetManager (CPU 상태)"]
        MR["MaterialRegistry"]
        AS["AssetLoader pending 목록"]
        W["World / Scene"]
        R["Renderer"]
    end
    subgraph Load["로딩 전용 worker"]
        AAL["AsyncAssetLoader"]
        SCH["전용 Scheduler (workerCount명)"]
        EV["EventQueue"]
    end
    subgraph Frame["프레임 worker"]
        FS["프레임 Scheduler"]
    end

    EL --> AAL
    AAL --> AM
    EL --> R
    EL --> W
    AAL --> SCH
    SCH --> EV
    EV --> AAL
    FS --> R
```

| 객체 | 소유자 | 스레드 | 역할 |
|---|---|---|---|
| `AssetManager` | `AssetLoader` | 메인 스레드만 | CPU 요청 슬롯, 상태, 오류, CPU 데이터 소유 |
| `AsyncAssetLoader` | `AssetLoader` | 요청·pump는 메인, 파싱은 전용 worker | 메시·텍스처·데이터셋 파싱 잡 제출, 완료 이벤트 큐, pending 결과 저장소 |
| `AssetLoader` | `Engine` | 메인 스레드 | 로딩 오케스트레이션, 예산 내 GPU 업로드, World 게시, 소유권 추적 |
| `MaterialRegistry` | `AssetLoader` | 메인 스레드 | CPU `MaterialDesc` 슬롯 |
| 로딩 worker Scheduler | `AsyncAssetLoader` | 전용 스레드 | 파일 읽기·glTF 파싱·이미지 디코딩·데이터셋 파싱 |
| 프레임 worker Scheduler | `Engine` | 프레임 worker | 컬링만 수행. 로딩과 분리되어 `cull()`의 `waitIdle()`이 파싱을 기다리지 않음 |

로딩 worker와 프레임 worker를 나누는 이유는 긴 파일 파싱이 컬링 잡 대기 시간에 섞이지 않게 하기 위해서입니다.
`Engine` 생성자에서는 Renderer를 만든 뒤 AssetLoader를 만들고 `assetLoader_->start()`로 로딩 worker를 시작합니다.
그리고 첫 씬도 세대 1에 묶이도록 `setSceneGeneration()`을 호출합니다.

---

## 2. 요청 시점

### 2.1 텍스처 요청: `Engine::requestTexture()` → `AssetLoader::requestTexture()`

텍스처는 GPU 핸들 슬롯을 먼저 예약하는 것이 핵심입니다.

1. `pendingTextures_`가 상한 16개에 도달했으면 요청을 거부합니다.
2. `renderer_.reserveTexture()`로 아직 내용이 없는 GPU 핸들 슬롯을 예약합니다.
   - 슬롯이 고갈되면 요청을 거부합니다.
3. 소유권에 따라 로딩 세대를 정합니다.
   - `Scene` 소유: 현재 `sceneGeneration`을 넘겨 씬 전환 시 stale 판정 대상으로 둡니다.
   - `App` 소유: 세대 0을 넘겨 씬 전환과 무관한 공유 자산으로 둡니다.
4. `AsyncAssetLoader::requestTexture(path, generation)`을 호출합니다.
   - 정지 상태이거나 텍스처 in-flight 한도(8)에 도달했거나 슬롯이 고갈되면 무효 핸들을 돌려줍니다.
   - 성공하면 `AssetManager` 슬롯을 `Queued`로 만들고 `Loading`으로 옮긴 뒤 디코딩 잡을 제출합니다.
   - `AsyncAssetLoader`가 실패하면 예약한 GPU 슬롯을 즉시 `destroyTexture()`로 정리합니다.
5. `AssetManager`에 소유권을 기록하고, `Scene` 소유면 `Scene`의 소유 텍스처 목록에 등록합니다.
6. `pendingTextures_`에 CPU 핸들과 예약 GPU 핸들을 함께 넣습니다.
7. CPU 텍스처 핸들을 앱에 돌려줍니다. 이 핸들은 `SceneObject::texture`나 `MaterialDesc::baseColorTexture`에 넣을 수 있습니다.

예약 GPU 핸들은 아직 `TextureRegistry::find()`가 nullptr입니다.
그래서 업로드가 끝나기 전까지 이 핸들을 쓰는 오브젝트는 `ScenePass`에서 1×1 흰색 fallback과 `useTexture = 0`으로 그려집니다.
별도 대기 없이 바로 씬을 구성할 수 있습니다.

### 2.2 메시 요청: `Engine::requestMesh()` → `AssetLoader::requestMesh()`

메시 요청은 텍스처와 달리 GPU 핸들을 미리 예약하지 않습니다.
대신 논리 씬에 배치 정보를 먼저 등록하고, 업로드가 끝났을 때 `SceneProxy`를 World에 게시합니다.

1. `pendingMeshes_`가 상한 16개에 도달했으면 거부합니다.
2. `resolveObjectMaterial(placement)`로 요청 시점의 재질 스냅샷을 확정합니다.
   - `SceneObject::material`이 유효하면 `MaterialRegistry`의 `MaterialDesc`에서 base color·metallic·roughness를 읽고, `baseColorTexture` CPU 핸들을 `findGpuTexture()`로 GPU 핸들에 바꿉니다.
   - 재질 핸들이 무효이면 `SceneObject`의 기존 `color`·`texture`와 기본 metallic 0·roughness 1을 씁니다.
   - 만료된 재질 핸들이면 경고를 남기고 기존 필드로 폴백합니다.
3. `AsyncAssetLoader::requestMesh(path, sceneGeneration)`으로 glTF 파싱 잡을 제출합니다.
   - 메시 in-flight 한도(8)와 슬롯 고갈을 확인합니다.
   - 성공하면 `AssetManager` 슬롯을 `Queued → Loading`으로 옮기고 잡을 제출합니다.
4. `AssetManager`에 소유권을 기록하고, `Scene` 소유면 `Scene`의 소유 메시 목록에 등록합니다.
5. `placement.mesh`에 돌려받은 CPU 핸들을 기록하고 `Scene`에 추가합니다.
6. `pendingMeshes_`에 CPU 핸들·배치·재질 스냅샷·요청 시각을 넣습니다.
7. CPU 메시 핸들을 앱에 돌려줍니다.

메시 요청 시점에는 `SceneProxy`가 아직 World에 없습니다.
World 게시는 로딩과 GPU 업로드가 모두 끝난 `pump()`에서 일어납니다.

### 2.3 데이터셋 요청: `Engine::requestDataset()` → `AssetLoader::requestDataset()` (6-C1)

데이터셋은 GPU 핸들을 예약하지 않고 App 소유 CPU 요청으로 등록합니다.

1. `AsyncAssetLoader::requestDataset(path)`으로 worker 파싱 잡을 제출합니다.
   - 데이터셋 in-flight 한도(8)와 슬롯 고갈을 확인합니다.
   - 성공하면 `AssetManager` 슬롯을 `Queued → Loading`으로 옮기고 `datasetHandles_`에 기록합니다.
2. 요청 세대는 항상 0(App 소유)이라 씬 전환과 무관하게 완료됩니다.
3. 파일 경로는 `contentRoot` 기준 상대 경로가 아니라 호출자가 준 파일시스템 경로를 그대로 씁니다.
4. CPU 완료는 `AssetLoader::pump()`가 `AssetManager`의 `CpuReady`/`Failed`로 반영합니다.

`Engine::dataset(handle)`은 `AssetManager::resolve<CpuDataset>()`가 준비된 경우에만
`DatasetMetadata`와 float32 샘플을 노출합니다. `unloadDataset(handle)`은 요청을 unload하고
목록에서 제거하며, 그 뒤 도착한 완료는 stale로 폐기합니다.

---

## 3. 로딩 worker 안의 파싱

`AsyncAssetLoader::requestMesh()`·`requestTexture()`·`requestDataset()`은 각각 `submitMesh()`/`submitTexture()`/`submitDataset()`로 전용 `Scheduler`에 잡을 하나 제출합니다.

```mermaid
sequenceDiagram
    participant Main as 메인 스레드
    participant AAL as AsyncAssetLoader
    participant AM as AssetManager
    participant W as 로딩 worker
    participant Q as EventQueue

    Main->>AAL: requestMesh/requestTexture(path, gen)
    AAL->>AM: request() → Queued
    AAL->>AM: beginLoad() → Loading
    AAL->>AAL: PendingLoad shared_ptr 생성·보관
    AAL->>W: Scheduler::submit(job)
    AAL-->>Main: CPU 핸들 반환
    W->>W: loadGltfFile / loadGltfTexture
    W->>W: PendingLoad에 CpuMesh/CpuImage 또는 오류 저장
    W->>Q: publish(MeshLoadCompleted / TextureLoadCompleted)
    Note over W,Q: payload는 핸들·오류·세대만. CPU 데이터는 PendingLoad에 있음
```

worker가 하는 일은 다음과 같습니다.

- `meshParse_`가 주입되어 있으면 그 함수를, 아니면 `gltf::loadGltfFile(contentRoot, path)`를 호출합니다.
- `textureParse_`가 주입되어 있으면 그 함수를, 아니면 `gltf::loadGltfTexture(contentRoot, path)`를 호출합니다.
- `datasetParse_`가 주입되어 있으면 그 함수를, 아니면 `dataset::loadDatasetFile(path)`를 호출합니다.
- 성공하면 CPU 결과(`CpuMesh`/`CpuImage`/`CpuDataset`)와 sampler·메타데이터를 요청 전용 `PendingMeshLoad`/`PendingTextureLoad`/`PendingDatasetLoad`에 저장합니다.
- 실패하면 오류 코드와 상세 문자열을 저장합니다.
- 읽기·파싱 시간(`readNs`, `parseNs`/`decodeNs`)과 시작·종료 시각을 기록합니다.
- 완료 이벤트 `MeshLoadCompleted{handle, error, sceneGeneration}`, `TextureLoadCompleted{...}`, `DatasetLoadCompleted{...}`를 `EventQueue`에 게시합니다.

worker는 `AssetManager`를 직접 건드리지 않습니다.
완료 이벤트 큐와 잡 큐 용량은 메시·텍스처·데이터셋 in-flight 한도 합(기본 24)의 세 배보다 크게 잡아, 최대 `3 × limit` 완료 이벤트가 쌓여도 publish가 실패하지 않게 합니다.
기본 `jobQueueCapacity`는 `3 * gltf::kGltfBudgets.inFlightRequests`(=24)이고 `eventCapacity` 기본 32는 이 조건을 만족합니다.
그래도 queue가 가득 차면 worker는 `publish()`가 성공할 때까지 `yield()`로 재시도합니다.

`AsyncAssetLoader`는 완료 이벤트 핸들러를 생성자에서 `Dispatcher`에 등록합니다.
핸들러는 이벤트의 핸들로 `pendingMeshes_`/`pendingTextures_`에서 요청을 찾아 제거하고 in-flight 카운터를 줄입니다.

세대 검사는 여기서 합니다.

- `sceneGeneration == 0`: 씬에 묶이지 않은 공유 자산이므로 현재 세대와 무관하게 반영합니다.
- `sceneGeneration != 0 && != currentSceneGeneration_`: 씬이 바뀐 뒤 도착한 늦은 완료이므로 `stale`로 버립니다.
- 요청이 이미 unload되어 pending 목록에 없어도 `stale`입니다.

성공하면 `AssetManager::complete()`로 CPU 데이터를 옮기고 상태를 `CpuReady`로 바꿉니다.
실패하면 `AssetManager::fail()`로 `Failed` 상태와 오류를 기록합니다.
텍스처의 `NoTextureReference`는 "baseColorTexture 참조가 없는 정상적인 단색 대체"이므로 실패로 세지 않고 `textureUnreferenced`만 올립니다.

---

## 4. 프레임 경계의 pump

`Engine::pumpFrame()`은 매 프레임 렌더 전에 다음 순서로 에셋을 처리합니다.

```text
1. Window::pollEvents()
2. scheduler_.waitIdle() — 이전 프레임 컬링 잡 완료 보장
3. eventQueue_.consume(eventDispatcher_) — 엔진 이벤트 처리
4. assetLoader_->pump() — 로딩 완료 소비 + 예산 내 GPU 업로드·World 게시
5. 최소화·리사이즈·입력 처리
6. FrameLoop::frame() — 이번 프레임 렌더
```

즉 `pump()` 결과는 같은 프레임의 렌더와 컬링에 바로 반영됩니다.

### 4.1 완료 이벤트 소비

`AssetLoader::pump()`는 먼저 `AsyncAssetLoader::pump()`를 부릅니다.
이 함수가 `EventQueue::consumeAvailable(dispatcher_)`로 이번에 쌓인 완료 이벤트를 메인 스레드에서 디스패치하고, 소비한 이벤트·성공·실패·stale 수를 `AsyncLoadFrameStats`로 돌려줍니다.

그다음 GPU 업로드 예산을 만듭니다.

```text
bytesLeft   = uploadBytesPerFrame_ (기본 16MiB, --upload-bytes로 변경 가능)
uploadsLeft = kGltfBudgets.uploadsPerFrame (4)
```

### 4.2 텍스처 업로드를 먼저 처리

`pumpTextures(budget)`를 `pumpMeshes(budget)`보다 먼저 돌립니다.
씬에 색이 먼저 나타나게 하고, 큰 메시 업로드를 다음 프레임으로 미루기 위해서입니다.

`pendingTextures_`를 앞에서부터 순회하며 다음을 확인합니다.

1. `AssetManager::state()`가 없으면(요청이 unload됨) 예약 GPU 슬롯을 파괴하고 pending에서 제거합니다.
2. 상태가 `Failed`면 예약 GPU 슬롯을 파괴하고 CPU 요청을 unload합니다.
   `NoTextureReference`만은 정상 단색 대체이므로 dropped로 세지 않습니다.
3. `CpuReady`가 아니면 다음 항목으로 넘어갑니다.
4. `uploadsLeft == 0`이면 이번 프레임에서는 미루고 `uploadDeferred`를 올립니다.
5. `CpuImage`를 resolve하고 픽셀 형식을 RHI 형식으로 옮깁니다.
   - `Rgba8Linear` → `R8G8B8A8Unorm`
   - 그 외(`Rgba8Srgb`) → `R8G8B8A8Srgb`
6. `planTextureUpload(uploadData, uploadBytesPerFrame_)`로 한 자원의 절대 상한을 검사합니다.
   - 실패하면 로그 후 예약 GPU 슬롯을 파괴하고 CPU 요청을 unload합니다.
7. 계획한 staging 크기가 남은 `bytesLeft`보다 크면 이번 프레임은 미루고 `uploadDeferred`를 올립니다.
8. `renderer_.fillTexture(pending.gpu, uploadData)`를 호출합니다.
   - 내부에서 staging 버퍼 → image 복사, mipmap blit, layout 전이, fence 대기, image view·descriptor set 기록까지 끝냅니다.
   - 실패하면 `fillTexture()`가 예약 슬롯을 이미 정리합니다. AssetLoader는 CPU 요청만 unload하고 `uploadDropped`를 올립니다.
9. 성공하면 `textureBindings_`에 CPU 핸들 ↔ GPU 핸들 대응을 추가합니다.
   - `Scene` 소유면 `sceneOwnedGpuTextures_`에 GPU 핸들을 기록합니다.
10. 예산에서 `stagingBytes`를 빼고 `uploadsLeft`를 줄이며 업로드 총계를 갱신합니다.
11. GPU 게시가 끝났으므로 `AssetManager::unload()`로 CPU 이미지를 즉시 해제하고 pending에서 제거합니다.

업로드 후 CPU 핸들에 대한 `findGpuTexture()`는 `textureBindings_`에서 GPU 핸들을 찾습니다.

### 4.3 메시 업로드와 World 게시

`pumpMeshes(budget)`도 비슷하게 `pendingMeshes_`를 순회합니다.

1. 상태가 없거나 `Failed`면 CPU 요청을 정리하고 pending에서 제거합니다.
2. `CpuReady`가 아니면 넘어갑니다.
3. `uploadsLeft == 0`이면 deferred로 미룹니다.
4. `CpuMesh`를 resolve해 `MeshUploadData`로 변환합니다.
   - vertices 바이트, stride `sizeof(CpuVertex) = 32`, indices 배열
5. `planMeshUpload(uploadData, uploadBytesPerFrame_)`로 절대 상한과 layout을 계산합니다.
   - 실패하면 로그 후 CPU 요청을 unload합니다.
6. staging 크기가 남은 예산보다 크면 deferred로 미룹니다.
7. `renderer_.createMesh(uploadData)`로 GPU 업로드를 수행합니다.
   - staging → device-local 정점·인덱스 버퍼 복사, fence 대기, `MeshRegistry` 등록까지 동기로 끝납니다.
   - 실패하면 CPU 요청을 unload하고 dropped를 올립니다.
8. 성공하면 최종 월드 변환과 경계를 계산합니다.
   - `meshTransform`은 glTF 노드의 column-major 월드 변환입니다.
   - `worldTransform = transformEnabled_ ? placement.transform * meshTransform : meshTransform`
   - `worldBounds = transformed(mesh->bounds, worldTransform)`
9. `world_.add(makeSceneProxy(placement, worldTransform, worldBounds, gpuMesh, pending.materialSnapshot))`로 `SceneProxy`를 게시합니다.
   - 재질은 요청 시점에 찍어 둔 스냅샷을 씁니다.
   - `Scene` 소유면 `sceneOwnedGpuMeshes_`에 GPU 핸들을 기록합니다.
10. 예산을 차감하고 업로드 총계를 갱신합니다.
11. `AssetManager::unload()`로 CPU 메시를 즉시 해제하고 pending에서 제거합니다.

World에 추가된 순서가 draw 순서이므로, 로딩이 여러 프레임에 걸쳐 완료되면 완료된 순서대로 World 뒤에 추가됩니다.
같은 씬 요청 순서를 유지하려면 요청 수를 예산 안에 맞추거나 한 프레임에 모두 올리는 것이 좋습니다.

### 4.4 `findGpuTexture()`와 재질 스냅샷

`findGpuTexture(cpuHandle)`는 두 곳을 봅니다.

1. 아직 GPU 업로드 전인 `pendingTextures_`
2. 업로드가 끝난 `textureBindings_`

그래서 텍스처 요청 직후 메시 요청을 보내도 `resolveObjectMaterial()`이 예약된 GPU 핸들을 찾아 `MaterialSnapshot`에 넣을 수 있습니다.
이 예약 핸들은 업로드 전까지 ScenePass에서 fallback 흰색으로 그려지고, `fillTexture()`가 성공하면 같은 핸들이 실제 텍스처 descriptor set을 갖게 됩니다.
재질을 나중에 파괴하거나 수정해도 이미 게시된 `SceneProxy`는 스냅샷 값을 유지합니다.

### 4.5 비동기 업로드 큐 경로 (5-C2)

`Renderer`는 `AsyncUploadQueue`를 소유하며, `MeshUploader`가 업로드 요청을 그 큐에 기록한다.
`MeshUploader::upload()`는 버퍼 생성·staging 복사·command 기록을 helper로 나눠 수행하고,
업로드 큐가 활성이면 fence를 기다리지 않고 staging을 큐 슬롯에 맡긴 뒤 반환한다.
`FrameLoop::frame()`은 acquire 직후 `Renderer::flushUploads()`로 열린 배치를 제출하고,
반환된 세마포어를 그래픽스 submit의 `uploadWaitSemaphore`로 연결한다.
CPU는 업로드 fence를 기다리지 않으며 업로드 슬롯 fence 대기만 `queueWaitNs`에 합산된다.
텍스처 업로드는 bindless descriptor 배열 갱신과 `vkCmdBlitImage`의 그래픽스 큐 제약 때문에
해당 조건에서 기존 동기 경로로 폴백한다.

---

## 5. 실패·취소·씬 전환

### 5.1 실패 처리 요약

| 상황 | CPU 상태 | GPU/World 처리 | 화면 |
|---|---|---|---|
| 메시 파싱 실패 | `Failed` → unload | pending 제거 | 해당 물체 없음, 기존 씬 유지 |
| 메시 업로드 상한·실패 | unload | pending 제거 | 해당 물체 없음 |
| 텍스처 파싱 실패 | `Failed` → unload | 예약 GPU 슬롯 파괴, pending 제거 | 단색 `baseColorFactor` |
| `NoTextureReference` | `Failed` → unload | 예약 슬롯 파괴, dropped 카운트 안 함 | 단색 `baseColorFactor` |
| 텍스처 업로드 상한·실패 | unload | 예약 슬롯 파괴(또는 `fillTexture`가 정리) | 단색 `baseColorFactor` |
| 데이터셋 파싱 실패 | `Failed` → unload | 해당 없음 | 기존 데이터·씬 유지, 오류 코드·로그 기록 |
| 세대 불일치(stale) | 반영하지 않음 | pending 소유자가 정리 | 새 씬에 영향 없음 |

실패는 그 요청의 씬·월드만 영향하고 기존에 그려지던 씬은 유지됩니다.

### 5.2 `switchScene()`과 씬 세대

`Engine::switchScene()`은 다음 순서로 동작합니다.

1. `unloadScene()`으로 현재 씬을 내립니다.
2. `sceneGeneration_`을 1 증가시킵니다.
3. `assetLoader_->setSceneGeneration(sceneGeneration_)`으로 로더의 현재 세대를 갱신합니다.

`unloadScene()`은 다음을 수행합니다.

1. `World`를 비우고 선택 상태를 지웁니다.
2. `Scene`이 소유한 CPU 메시·텍스처 핸들을 복사한 뒤 `Scene`을 비웁니다.
3. `cancelPendingSceneWork()`로 사라진 씬에 게시할 예정이던 로딩을 취소합니다.
4. `Scene` 소유 CPU 자산을 `AssetManager`에서 unload합니다. App 소유는 유지합니다.
5. 사라진 씬 텍스처의 CPU↔GPU 바인딩을 `textureBindings_`에서 제거합니다.
6. `unloadSceneGpu(lastSubmittedFrameIndex())`로 씬 소유 GPU 자원을 지연 파괴합니다.

`cancelPendingSceneWork()`의 규칙은 다음과 같습니다.

- **pending 텍스처**: `Scene` 소유만 예약 GPU 슬롯을 파괴하고 CPU 요청을 unload하며 pending에서 제거합니다. `App` 소유는 공유 자산이므로 세대 0으로 계속 로딩하고 완료되면 새 씬에서 재사용할 수 있습니다.
- **pending 메시**: 소유권과 무관하게 모두 CPU 요청을 unload하고 pending 목록을 비웁니다. `placement`가 이미 사라진 씬의 좌표·재질을 담고 있어, 남겨 두면 다음 `pump()`가 새 World에 유령 물체를 추가하기 때문입니다.

이미 로딩 worker에서 실행 중이던 잡은 끝까지 실행되어 완료 이벤트를 게시하지만, `AsyncAssetLoader`의 세대 검사와 pending 목록 부재 검사에서 stale로 폐기됩니다.

### 5.3 GPU 자원 지연 파괴

`unloadSceneGpu(frameIndex)`는 `renderer_.destroyMeshDeferred()`와 `destroyTextureDeferred()`를 호출합니다.
이 함수들은 먼저 Registry에서 핸들을 detach해 **신규 프레임이 더 이상 이 핸들을 찾을 수 없게** 합니다.
그리고 마지막 제출 프레임의 fence가 완료된 뒤 실제 GPU 버퍼·image·descriptor set을 파괴하도록 `ResourceDeletion`에 맡깁니다.
그래서 씬 전환 직후에도 아직 GPU에서 실행 중인 이전 프레임 제출을 안전하게 기다립니다.

### 5.4 종료

`Engine::~Engine()`은 FrameLoop와 Renderer를 파괴하기 전에 `assetLoader_->shutdown()`을 호출합니다.
`shutdown()`은 다음을 수행합니다.

1. 로딩 worker를 stop하고 join합니다.
2. 아직 예약만 된 텍스처 슬롯을 `destroyTexture()`로 파괴하고 CPU 이미지 요청을 unload합니다.
3. GPU 게시 전인 pending 메시의 CPU 요청과 `datasetHandles_`의 데이터셋 요청을 unload합니다.
4. `AssetManager` 통계에서 살아 있는 메시·텍스처·데이터셋 요청·`CpuReady` 수·CPU 바이트가 모두 0인지 assert와 로그로 확인합니다.

`AssetLoader` 소멸자도 `AsyncAssetLoader`를 stop/join합니다.
그 뒤 `FrameLoop`이 fence와 `waitIdle`을 마치고, Renderer가 남은 GPU mesh·texture·instance slot·pass 자원을 해제합니다.

---

## 6. 통계와 로그

`AssetLoader::totals()`는 다음 누적 카운터를 제공합니다.

| 구분 | 필드 |
|---|---|
| 로딩 | `loadEvents`, `loadCompleted`, `loadFailed`, `loadStale` |
| 타입별 완료·실패 | `meshCompleted`, `textureCompleted`, `datasetCompleted`, `meshFailed`, `textureFailed`, `textureUnreferenced`, `datasetFailed` |
| 업로드 | `uploads`, `meshUploads`, `textureUploads`, `datasetUploads`, `uploadBytes`, `datasetUploadBytes`, `uploadDeferred`, `datasetUploadDeferred`, `uploadDropped` |

`AssetManager::stats()`는 종료·전환 검증용으로 `liveRequests`, `cpuReady`, `cpuBytes`, `liveTextureRequests`, `cpuImages`, `cpuImageBytes`, `liveDatasetRequests`, `cpuDatasets`, `cpuDatasetBytes`를 제공합니다.
데이터셋 요청 완료 로그는 `dataset load timing:`과 실패 시 `dataset load failed:`를 남기며, `AssetLoader::totals()`는 `datasetCompleted`/`datasetFailed`를 누적합니다.
6-C4부터 데이터셋은 `dataset request`(동기 반환 지연), `dataset upload complete`(업로드·Ready 시간), `dataset timing`(request latency·requestToCpuReady·ready·upload·upload CPU/GPU·uploadFrames) 로그를 남기고, `AssetLoader::lastDatasetTiming()`·`peakDatasetCpuBytes()`와 벤치마크 `benchmark: dataset timing` 줄·JSON `dataset`/`assets`/`peak`에 같은 값을 기록합니다.
6-C5부터 `DatasetService`의 `request/replace/cancel/snapshot` 의미 API와 `DatasetStatus`의 오류 범주·메시 키·복구 가능 여부·전체 메타데이터를 `benchmark: dataset` 로그와 JSON `dataset`·헤드리스 로그에 같은 필드로 기록하고, `benchmark: data parameters`·JSON `dataParameters`가 중립 파라미터 상태를 남깁니다.

요청별 로그에는 다음 시간이 남습니다.

- `queue`: 요청부터 파싱 시작까지 대기
- `read`: 파일 읽기와 외부 버퍼 읽기
- `parse` 또는 `decode`: 파싱·이미지 디코딩
- `publish`: 파싱 종료부터 메인 스레드 반영까지
- `requestToCpuReady`: 요청부터 CPU 준비 완료까지
- `upload`: GPU 업로드 시간 (fence 대기 포함)
- `requestToGpuReady`: 요청부터 GPU 준비 완료까지

---

## 7. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/engine/asset_loader.hpp`](../../../src/nxt/engine/asset_loader.hpp), [`asset_loader.cpp`](../../../src/nxt/engine/asset_loader.cpp) | 요청·pending 목록·pump 예산·World 게시·씬 취소·종료 정리 |
| [`src/nxt/assets/loading/async_asset_loader.hpp`](../../../src/nxt/assets/loading/async_asset_loader.hpp), [`async_asset_loader.cpp`](../../../src/nxt/assets/loading/async_asset_loader.cpp) | 전용 worker Scheduler, 파싱 잡, 완료 이벤트, 세대 검사 |
| [`src/nxt/assets/loading/asset_manager.hpp`](../../../src/nxt/assets/loading/asset_manager.hpp) | CPU 요청·상태·소유권·데이터 슬롯 |
| [`src/nxt/assets/loading/events.hpp`](../../../src/nxt/assets/loading/events.hpp) | 완료 이벤트 payload (메시·텍스처·데이터셋) |
| [`src/nxt/assets/dataset/dataset_parser.cpp`](../../../src/nxt/assets/dataset/dataset_parser.cpp), [`dataset_contract.hpp`](../../../src/nxt/assets/dataset/dataset_contract.hpp) | 데이터셋 파싱·메타데이터·구조적 오류 계약 (6-C1) |
| [`src/nxt/assets/types/cpu_dataset.hpp`](../../../src/nxt/assets/types/cpu_dataset.hpp) | CPU 데이터셋 결과 타입 |
| [`src/nxt/renderer/mesh/mesh_upload.cpp`](../../../src/nxt/renderer/mesh/mesh_upload.cpp) | staging→GPU 버퍼 업로드와 fence 동기화 |
| [`src/nxt/renderer/texture/texture_upload.cpp`](../../../src/nxt/renderer/texture/texture_upload.cpp) | 이미지 업로드·mipmap·descriptor set 기록 |
| [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) | `pumpFrame()` 순서, `unloadScene()`, `switchScene()`, `~Engine()` |
