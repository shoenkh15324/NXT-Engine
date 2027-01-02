# UI 컴포넌트 설계 (`nxt::ui`)

이 문서는 7-A0에서 추가된 UI 어댑터 계층을 처음 보는 사람도 이해할 수 있도록 설명합니다.
한 줄로 말하면, **UI 라이브러리(Dear ImGui)를 엔진과 렌더러에서 직접 쓰지 않도록 사이에 두는 얇은 번역기**입니다.

---

## 1. 왜 UI 어댑터가 필요한가

UI 라이브러리를 엔진 코드 곳곳에서 직접 부르면 다음과 같은 문제가 생깁니다.

- 나중에 다른 UI 라이브러리로 바꾸기 어렵습니다.
- 엔진·렌더러 공개 헤더에 외부 라이브러리 타입이 새어 나갑니다.
- UI가 GPU 리소스나 파이프라인을 직접 만지게 됩니다.
- UI를 끈 빌드와 헤드리스 빌드가 복잡해집니다.

그래서 7-A0는 UI 라이브러리와 엔진 사이에 **중립 계약(neutral contract)** 을 두었습니다.
UI 라이브러리는 `UiDrawData`라는 단순한 정점·인덱스·draw 명령 목록으로만 바꿔 전달합니다.

```text
UI 라이브러리 (ImGui, backends/imgui 내부)
   │  UiDrawData로 변환
   ▼
nxt::ui 중립 계약 (ui_types.hpp, ui_backend.hpp)
   │  FrameContext::uiDrawData
   ▼
Renderer::UiPass  →  GPU
```

---

## 2. 주요 중립 타입 (`src/nxt/ui/ui_types.hpp`)

| 타입 | 뜻 |
|---|---|
| `UiVertex` | UI 정점 하나. 화면 좌표(x,y), 텍스처 좌표(u,v), 색상(RGBA8)을 가집니다. 20바이트입니다. |
| `UiDrawCommand` | “이 인덱스 범위를 이 텍스처와 이 clip 사각형으로 그려라”는 명령입니다. |
| `UiClipRect` | UI가 잘라서 그릴 픽셀 사각형입니다. |
| `UiDrawData` | 한 프레임의 정점·인덱스·draw 명령을 담는 그릇입니다. |
| `UiFrameInput` | UI에 넘기는 입력 스냅숏(화면 크기, 마우스 위치, 버튼, 휠)입니다. |
| `UiTextureId` | UI가 참조하는 텍스처 번호입니다. 7-A0는 폰트 아틀라스 하나만 씁니다. |

`clampUiClipRect()`는 화면 밖으로 나간 clip 사각형을 0 이상의 픽셀 범위로 잘라 줍니다.
이 함수는 GPU 없이도 단위 테스트할 수 있습니다.

---

## 3. 백엔드 인터페이스 (`src/nxt/ui/ui_backend.hpp`)

```cpp
class UiBackend {
public:
    virtual bool initialize(const UiBackendDesc& desc) = 0;
    virtual const UiFontAtlas& fontAtlas() const noexcept = 0;
    virtual void beginFrame(const UiFrameInput& input) = 0;
    virtual void buildDrawData(UiDrawData& out) = 0;
};
```

- `initialize()`는 폰트와 UI 라이브러리 상태를 준비합니다.
- `fontAtlas()`는 UI 글자를 그릴 때 쓰는 폰트 이미지(RGBA8)를 돌려줍니다.
- `beginFrame()`은 입력을 반영하고 이번 프레임 UI를 구성합니다.
- `buildDrawData()`는 UI 라이브러리의 출력을 중립 `UiDrawData`로 변환합니다.

`createDefaultUiBackend()`는 빌드 설정에 따라 기본 백엔드를 만듭니다.
`NXT_USE_UI=OFF`로 빌드하면 `nullptr`을 돌려주므로 UI 관련 코드 없이도 엔진이 컴파일됩니다.

---

## 4. Dear ImGui 어댑터 (`src/nxt/ui/backends/imgui/`)

7-A0의 UI 라이브러리는 **Dear ImGui**로 결정했습니다. 자세한 비교와 이유는
[UI 라이브러리 결정](../decisions/0001-ui-library.md)을 참고하세요.

`ImGuiBackend`는 ImGui를 직접 엔진에 노출하지 않고 다음 일만 합니다.

1. `ImGui::CreateContext()`로 컨텍스트를 만듭니다.
2. 폰트 아틀라스를 만듭니다. `--ui-font PATH`가 있으면 해당 TTF/OTF에서 한글 글리프 범위를 읽고, 없거나 실패하면 기본 폰트를 씁니다.
3. `beginFrame()`에서 `UiFrameInput`을 ImGui IO로 옮기고 최소 진단 창을 그립니다.
4. `buildDrawData()`에서 ImGui draw list를 `UiDrawData`로 복사합니다.

> 7-A0의 “NXT UI” 창은 **최소 진단용**입니다. 실제 패널·Inspector·Dataset Browser는 7-A2부터 붙습니다.

---

## 5. 엔진·샌드박스 연결

- `RenderFeatures::ui`가 UI 사용 스위치입니다. 기본값은 `off`입니다(기존 3D 기준선 보존).
- 샌드박스 옵션은 `--ui on|off`, `--ui-font PATH`입니다.
- `Engine`은 시작할 때 `UiBackend`를 초기화하고, `fontAtlas()`를 `Renderer::setUiFontAtlas()`로 넘깁니다.
- 매 프레임 `Engine::pumpFrame()`은 마우스·화면 크기로 `UiFrameInput`을 만들고 `UiDrawData`를 채운 뒤 `FrameContext::uiDrawData`로 렌더러에 넘깁니다.
- 렌더러는 `UiPass`로 이를 그립니다. 자세한 렌더링 순서는 [UI 패스 문서](../03-pipeline/passes/ui-pass.md)에 있습니다.

```bash
# UI 켜기
./build/gcc/apps/sandbox/sandbox --ui on

# 한글 폰트 지정
./build/gcc/apps/sandbox/sandbox --ui on --ui-font /path/to/NotoSansKR-Regular.otf
```

---

## 6. 경계 규칙

- `nxt::ui` 공개 헤더에는 ImGui 타입이 없습니다.
- `renderer`는 `UiDrawData`만 소비하고 ImGui 헤더를 포함하지 않습니다.
- UI는 GPU 리소스·파이프라인·커맨드 버퍼를 직접 만들지 않습니다. 폰트 아틀라스도 기존 `TextureUploader` 경로를 통해 올라갑니다.
- UI가 꺼져 있거나 `UiDrawData`가 비어 있으면 `UiPass`는 아무것도 기록하지 않습니다.

---

## 7. 관련 파일

| 경로 | 역할 |
|---|---|
| `src/nxt/ui/ui_types.hpp` | 중립 정점·명령·draw 데이터·입력 타입 |
| `src/nxt/ui/ui_backend.hpp` | 백엔드 인터페이스와 폰트 아틀라스 |
| `src/nxt/ui/backends/imgui/` | Dear ImGui 어댑터 구현 |
| `src/nxt/renderer/passes/ui/ui_pass.*` | UI 패스 구현 |
| `shaders/ui/ui.vert`, `ui.frag` | UI 정점·프래그먼트 셰이더 |
| `tests/nxt/ui/` | UI 계약 단위 테스트 |
