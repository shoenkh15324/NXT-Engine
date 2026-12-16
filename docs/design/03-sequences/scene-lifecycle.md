# 씬 수명 시퀀스

오브젝트가 씬에 추가되고, GPU에 게시되고, 씬이 바뀔 때 어떻게 정리되는지를 설명합니다.

---

## 1. 오브젝트를 넣는 두 가지 길

| 길 | 언제 쓰나 | 방식 |
|---|---|---|
| `addObject()` | 메시가 없는 오브젝트(단위 삼각형 폴백, 클립 공간 회귀 모드) | 즉시. 논리 씬(Scene)과 렌더 월드(World)에 바로 게시합니다. |
| `requestMesh()` | 파일에서 메시를 읽을 때 | 비동기. worker가 파싱하고, 다음 `AssetLoader::pump()`에서 GPU에 올려 게시합니다. |

절차적으로 만든 메시를 직접 올릴 수도 있습니다.
`Engine::createMesh()`로 GPU 핸들을 만들고 `Engine::world()`에 `SceneProxy`를 넣으면 됩니다.
다만 논리 씬(Scene) 목록에는 들어가지 않으므로, 씬 단위 정리 대상이 아닙니다.

```mermaid
flowchart TD
    A["addObject() 호출"] --> B["transformEnabled에 따라 모델 행렬 확정"]
    B --> C["월드 경계 상자 계산 (transformed)"]
    C --> D["SceneProxy를 World에 게시"]
    D --> E["Scene에 논리 객체 등록"]
    E --> F["다음 프레임부터 컬링·그리기 대상"]
```

비동기 길(`requestMesh`)에서는 요청 즉시 배치 정보가 씬에 등록되고, 파싱이 끝나면 `AssetLoader::pump()`가 예산 안에서 보내며 GPU 업로드를 합니다.
업로드가 끝나면 CPU 사본은 바로 해제합니다.
예산이 모자라면 다음 프레임으로 미루고, 한계 초과나 실패면 요청만 정리합니다.

---

## 2. 씬 전환과 언로드

```mermaid
flowchart TD
    A["switchScene()"] --> B["unloadScene()"]
    B --> C["1. World 비우기 + 선택 해제"]
    C --> D["2. Scene 소유 CPU 자산 핸들 복사 후 Scene 비우기"]
    D --> E["3. 미완료 작업 취소 - Scene 소유만 취소, App 소유는 유지"]
    E --> F["4. Scene 소유 CPU 자산 해제"]
    F --> G["5. GPU 바인딩 해제 + GPU 자원 해제 예약"]
    G --> H["6. 씬 세대 증가 + AssetLoader에 통지"]
```

세대(generation)가 핵심입니다.
씬을 바꾸면 세대가 올라갑니다.
이전 세대에 속한 비동기 완료 결과는 새 씬에 게시되지 않고 버려집니다(stale 폐기).
그래서 느리게 끝난 로딩이 새 씬을 오염시키지 않습니다.

소유권도 여기서 갈립니다.
**Scene 소유** 자산은 언로드 때 함께 해제되고, **App 소유** 자산은 씬이 바뀌어도 살아서 다음 씬에서 재사용할 수 있습니다.

---

## 3. 선택 상태

좌클릭 피킹으로 고른 오브젝트는 `Engine::selectedObject()`에 월드 기준 인덱스로 보관합니다.
씬을 언로드하면 선택도 함께 지워집니다.
인덱스만 들고 있으므로, 월드 자체를 바꾸는 API가 생기면 그때 무효화 규칙을 다시 정해야 합니다.

---

## 4. 핵심 코드

- [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) — `addObject()`, `unloadScene()`, `switchScene()`
- [`src/nxt/engine/asset_loader.cpp`](../../../src/nxt/engine/asset_loader.cpp) — 비동기 게시·예산·세대 검사
- [`src/nxt/engine/scene/scene.cpp`](../../../src/nxt/engine/scene/scene.cpp) — 논리 씬 보관
- [`src/nxt/engine/scene/scene_proxy_bridge.cpp`](../../../src/nxt/engine/scene/scene_proxy_bridge.cpp) — 논리 객체→SceneProxy 변환
