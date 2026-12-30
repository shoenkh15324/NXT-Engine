# 씬 수명 시퀀스

오브젝트가 씬에 추가되고, GPU에 게시되고, 매 프레임 컬링·배칭·그리기로 이어지며, 씬이 바뀔 때 어떻게 정리되는지 설명합니다.

비동기 로딩 worker와 프레임 예산 업로드의 상세한 순서는 [async-asset-loading.md](async-asset-loading.md)에 있습니다.

---

## 1. 오브젝트를 넣는 길

| 길 | 언제 쓰나 | World 게시 시점 | Scene 소유 여부 |
|---|---|---|---|
| `addObject()` | 메시가 없는 오브젝트(단위 삼각형 폴백, Clip 공간 회귀 모드) | 즉시 | Scene에 논리 객체 등록 |
| `requestMesh()` | glTF 파일에서 메시를 읽을 때 | 로딩 + GPU 업로드 완료 뒤 `pump()`에서 | 소유권에 따라 Scene 또는 App |
| `requestTexture()` | glTF 이미지를 읽을 때 | 업로드 전에는 예약 GPU 핸들로 fallback 표시, `fillTexture()` 뒤 실제 텍스처 | 소유권에 따라 Scene 또는 App |
| `createMesh()` 직접 호출 | 절차적으로 만든 GPU 핸들을 직접 넣을 때 | 앱이 `World::add()`에 직접 추가 | Scene 추적 밖 |

### 1.1 `addObject()`

`Engine::addObject(SceneObject object)`는 메시 핸들이 이미 유효하면 거부합니다.
메시가 있는 물체는 `requestMesh()`를 쓰라는 계약입니다.

1. `transformEnabled`가 켜져 있으면 `object.transform`을 모델 행렬로 쓰고, 꺼져 있으면 단위 행렬을 씁니다.
2. `object.localBounds`에 모델 행렬을 적용해 월드 경계 상자를 계산합니다.
3. `AssetLoader::resolveObjectMaterial()`로 재질 스냅샷(base color, texture GPU 핸들, metallic, roughness)을 만듭니다.
4. `makeSceneProxy()`로 `SceneProxy`를 만들어 `World`에 추가합니다. 이때 `mesh`는 무효 핸들이므로 단위 삼각형 경로로 그려집니다.
5. 논리 씬 `Scene`에도 객체를 등록합니다.

`World`에 들어간 순서가 draw 순서입니다.
다음 프레임 컬링부터 이 오브젝트가 대상이 됩니다.

### 1.2 `requestMesh()`

`Engine::requestMesh()`는 `AssetLoader::requestMesh()`로 비동기 요청을 만듭니다.

1. 요청 시점에 `resolveObjectMaterial(placement)`로 재질 스냅샷을 확정합니다.
   - 텍스처 CPU 핸들은 `findGpuTexture()`로 예약 또는 업로드 완료된 GPU 핸들에 바꿉니다.
2. `AssetManager`에 CPU 메시 요청을 만들고 `Scene`에 배치 정보를 등록합니다.
   - 이 시점에는 `World`에 `SceneProxy`가 없습니다.
   - `placement.mesh`에는 CPU 메시 핸들이 들어갑니다.
3. 로딩 worker가 glTF를 파싱해 `CpuMesh`를 준비하고 완료 이벤트를 게시합니다.
4. 프레임 경계의 `pumpMeshes()`가 예산 안에서 `Renderer::createMesh()`로 업로드합니다.
5. 최종 월드 변환을 계산합니다.
   - `meshTransform`은 glTF 노드의 월드 변환입니다.
   - `transformEnabled`가 켜져 있으면 `placement.transform * meshTransform`, 꺼져 있으면 `meshTransform`입니다.
6. 최종 변환으로 경계 상자를 계산하고 `makeSceneProxy()`로 `SceneProxy`를 만들어 `World`에 게시합니다.
   - `mesh`는 업로드된 GPU 핸들입니다.
   - `color`, `texture`, `metallic`, `roughness`는 요청 시점의 재질 스냅샷입니다.
7. Scene 소유면 `sceneOwnedGpuMeshes_`에 GPU 핸들을 기록하고, CPU 사본은 즉시 unload합니다.

`pump()`는 `FrameLoop::frame()`보다 먼저 실행됩니다.
그래서 업로드가 끝난 프레임부터 바로 컬링·배칭·그리기 대상이 됩니다.

### 1.3 `requestTexture()`와 SceneProxy의 핸들

`Engine::requestTexture()`는 요청 즉시 `Renderer::reserveTexture()`로 GPU 슬롯만 예약하고 `AssetLoader::pendingTextures_`에 CPU↔GPU 핸들 쌍을 기록합니다.
이 CPU 핸들을 `SceneObject::texture`나 `MaterialDesc::baseColorTexture`에 넣으면, `SceneProxy`에는 예약된 GPU 핸들이 들어갑니다.

- 업로드 전: `TextureRegistry::find(reservedHandle)`이 nullptr이라 ScenePass가 1×1 흰색 fallback과 `useTexture=0`으로 그립니다.
- 업로드 후: `fillTexture()`가 같은 핸들 슬롯에 실제 `GpuTexture`를 채우므로, 이미 World에 있는 `SceneProxy`의 핸들이 별도 갱신 없이 실제 텍스처를 가리키게 됩니다.
- 업로드 실패: 예약 슬롯이 제거되고 `find()`는 계속 nullptr이므로 단색 경로가 유지됩니다.

자세한 세대·예산·취소 규칙은 [async-asset-loading.md](async-asset-loading.md)를 보세요.

### 1.4 `createMesh()` 직접 업로드

`Engine::createMesh()`로 GPU 핸들을 만든 뒤 앱이 `world().add(SceneProxy{...})`를 직접 호출할 수도 있습니다.
이 경로는 `Scene`의 소유 목록에 들어가지 않으므로 `switchScene()`의 씬 소유 GPU 지연 파괴 대상이 아닙니다.
수명은 앱이 관리해야 합니다.

---

## 2. 매 프레임 렌더링으로의 연결

`World`에 게시된 `SceneProxy`는 매 프레임 다음 순서로 렌더러에 전달됩니다.

```mermaid
flowchart TD
    A["World::objects() — SceneProxy 목록"] --> B["Engine::recordFrame"]
    B --> C["카메라 view·projection·frustum 계산"]
    C --> D["Renderer::cull — 병렬 프러스텀 컬링"]
    D --> E["DrawList — visible SceneProxy 포인터, 월드 순서 유지"]
    E --> F{"features.instancing?"}
    F -->|"on"| G["buildBatches(drawList, batchList)"]
    F -->|"off"| H["batchList 없음"]
    G --> I["FrameContext 구성"]
    H --> I
    I --> J["Renderer::record — InstanceUploader + RenderGraph"]
    J --> K["ShadowPass는 World 전체 캐스터 순회"]
    J --> L["ScenePass는 DrawList 또는 BatchList 소비"]
    K --> M["FrameLoop submit → present"]
    L --> M
```

### 2.1 컬링

`Renderer::cull()`은 `World`의 `SceneProxy`를 worker와 병렬로 검사합니다.
World 공간은 카메라 프러스텀과, Clip 공간은 clip 공간 프러스텀과 경계 상자를 비교합니다.
컬링 결과 `DrawList`는 월드 순서를 유지합니다.

### 2.2 배칭과 업로드

`features.instancing`이 켜져 있으면 `buildBatches()`가 visible 목록에서 `BatchList`를 만듭니다.
visible 순서를 유지하며 key가 같은 오브젝트를 배치로 묶습니다.
그다음 `Renderer::record()`가 `InstanceUploader`로 이번 프레임 인스턴스 버퍼를 올립니다.
자세한 내용은 [batching-instancing.md](batching-instancing.md)에 있습니다.

### 2.3 그림자 캐스터와 ScenePass

- **ShadowPass**는 `DrawList`가 아니라 `World`를 직접 순회합니다.
  `World` 공간이고 `castsShadow=true`이며 GPU 메시가 있는 캐스터를 오브젝트마다 그립니다.
- **ScenePass**는 인스턴스 경로가 유효하면 `BatchList`를 소비하고, 아니면 `DrawList`의 `SceneProxy`를 하나씩 그립니다.

### 2.4 씬 소유 GPU 자원의 지연 파괴

오브젝트가 사라지거나 씬이 전환되면 `World`에서 참조가 제거되지만, 이전 프레임 제출이 아직 GPU에서 읽고 있을 수 있습니다.
그래서 씬 소유 GPU 메시·텍스처는 즉시 파괴하지 않고 `ResourceDeletion`에 맡깁니다.

1. `MeshRegistry::detach()` 또는 `TextureRegistry::detach()`가 핸들을 즉시 무효화해 신규 프레임이 더 이상 찾을 수 없게 합니다.
2. `ResourceDeletion::deferDestroy(frameIndex, ...)`에 마지막 제출 프레임 레인 인덱스와 파괴 람다를 넣습니다.
3. FrameLoop가 나중에 그 레인의 `waitFence()`를 통과하고 `deletion.collect(frameIndex)`를 호출할 때 실제 버퍼·image·descriptor set을 파괴합니다.

---

## 3. 씬 전환과 언로드

```mermaid
flowchart TD
    A["switchScene()"] --> B["unloadScene()"]
    B --> C["1. World 비우기 + selectedObject 초기화"]
    C --> D["2. Scene 소유 CPU 핸들 복사 후 Scene 비우기"]
    D --> E["3. cancelPendingSceneWork()"]
    E --> F["4. Scene 소유 CPU 자산 unload"]
    F --> G["5. releaseSceneTextureBindings()"]
    G --> H["6. unloadSceneGpu(lastSubmittedFrameIndex) — 지연 파괴 예약"]
    H --> I["7. sceneGeneration_ 증가"]
    I --> J["8. assetLoader_->setSceneGeneration(새 세대)"]
```

### 3.1 `cancelPendingSceneWork()`

씬이 사라졌을 때 아직 로딩·업로드 중인 요청을 정리합니다.

- **텍스처**: `Scene` 소유만 예약 GPU 슬롯을 `destroyTexture()`로 파괴하고 CPU 요청을 unload하며 pending에서 제거합니다. `App` 소유는 세대 0 공유 자산이므로 계속 로딩하고 새 씬에서 재사용합니다.
- **메시**: 소유권과 무관하게 모두 CPU 요청을 unload하고 pending 목록을 비웁니다. `placement`가 사라진 씬의 것이라 남겨 두면 새 `World`에 유령 물체를 추가하기 때문입니다.

이 단계는 `Scene` 소유 핸들을 unload하기 **전에** 호출해야 합니다.
그래야 `AssetManager::ownershipOf()`가 아직 `Scene`을 돌려줍니다.

### 3.2 세대(generation)

씬 세대는 늦게 끝난 로딩이 새 씬을 오염시키지 않게 합니다.

- Scene 소유 요청은 요청 시점의 `sceneGeneration`을 완료 이벤트에 싣습니다.
- App 소유 요청은 세대 0으로 제출됩니다.
- `switchScene()`이 세대를 올린 뒤 도착한 이전 세대 완료는 `AsyncAssetLoader`가 stale로 폐기합니다.
- 이미 worker가 끝낸 이벤트도 메인 스레드의 `pump()`에서 같은 검사를 거칩니다.

### 3.3 소유권 구분

| 소유권 | 씬 전환 시 | 예 |
|---|---|---|
| `Scene` | CPU 자원 unload, GPU 자원 지연 파괴, pending Scene 텍스처 취소 | 씬 전용 메시·텍스처 |
| `App` | 유지. 텍스처 pending도 계속 로딩 | 여러 씬이 공유하는 텍스처 |

메시 pending은 소유권과 무관하게 취소되지만, 이미 World에 게시된 App 소유 GPU 메시는 `Scene` 소유 목록에 없으므로 씬을 바꿔도 파괴되지 않습니다.

### 3.4 GPU 바인딩 표 정리

`AssetLoader::textureBindings_`는 CPU 텍스처 핸들에서 GPU 핸들을 찾는 표입니다.
씬이 사라진 뒤에도 남겨 두면 전환마다 누적되므로, `releaseSceneTextureBindings(ownedTextures)`로 사라진 씬이 소유했던 텍스처 바인딩만 제거합니다.

---

## 4. 선택 상태

좌클릭 피킹으로 고른 오브젝트는 `Engine::selectedObject()`에 `World` 기준 인덱스로 보관합니다.
`unloadScene()`은 `World`를 비울 때 선택도 함께 지웁니다.
현재 선택은 로그·조회용 상태이고 렌더링 강조에는 쓰지 않습니다.
World 인덱스만 들고 있으므로 World 순서를 바꾸는 API가 생기면 선택 무효화 규칙을 다시 정해야 합니다.

---

## 5. 핵심 코드

- [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) — `addObject()`, `unloadScene()`, `switchScene()`, `recordFrame()`
- [`src/nxt/engine/asset_loader.cpp`](../../../src/nxt/engine/asset_loader.cpp) — 비동기 게시·예산·세대 검사·씬 취소
- [`src/nxt/engine/scene/scene.cpp`](../../../src/nxt/engine/scene/scene.cpp) — 논리 씬 보관
- [`src/nxt/engine/scene/scene_proxy_bridge.cpp`](../../../src/nxt/engine/scene/scene_proxy_bridge.cpp) — 논리 객체→`SceneProxy` 변환
- [`src/nxt/renderer/world/world.hpp`](../../../src/nxt/renderer/world/world.hpp) — `SceneProxy` 목록
- [`src/nxt/renderer/scene/batch_list.cpp`](../../../src/nxt/renderer/scene/batch_list.cpp) — visible 목록 배칭
- [`src/nxt/engine/frame/frame_loop.cpp`](../../../src/nxt/engine/frame/frame_loop.cpp) — 지연 파괴 수집
