# 카메라와 런타임 입력 시퀀스

이 문서는 창 입력이 엔진에 들어와 카메라·환경·선택 상태를 바꾸고, 같은 프레임의 렌더링에 반영되는 흐름을 설명합니다.

프레임 전체 순서는 [frame.md](frame.md), 렌더링 입력 구성은 [rendering.md](rendering.md)를 함께 보세요.

---

## 1. 프레임 안에서 입력이 처리되는 위치

`Engine::pumpFrame()`은 입력을 렌더 바로 직전에 처리합니다.

```text
1. Window::pollEvents() — 이벤트와 입력 상태 갱신
2. 창이 닫혔으면 WindowClosed
3. scheduler_.waitIdle() + 이벤트 큐 consume
4. assetLoader_->pump() — GPU 업로드·World 게시
5. 최소화면 16ms 쉬고 Skipped
6. 창 크기와 swapchain 크기가 다르면 FrameLoop::recreate() + 카메라 aspect 갱신
7. inputState = Window::inputState()
8. handleFrameInput(inputState) — 환경 키, 캡처, 선택, 카메라 이동
9. 예약한 캡처 프레임이면 FrameLoop::requestCapture()
10. FrameLoop::frame() — recordFrame 콜백 실행
```

입력은 `recordFrame()`보다 먼저 적용되므로 WASD 이동·마우스 회전·키 토글이 같은 프레임의 view·projection과 렌더 결과에 반영됩니다.

---

## 2. 플랫폼 입력 상태

### 2.1 InputState

`platform::input::InputState`는 마지막 `pollEvents()` 이후의 입력 상태를 담습니다.

| 필드 | 유지 기간 | 의미 |
|---|---|---|
| `keyDown[]` | 키를 누르는 동안 | 현재 눌린 키 |
| `keyPressed[]` | poll 한 번 | 이번 poll에서 새로 눌린 키 엣지 |
| `mouseButtonDown[]` | 버튼을 누르는 동안 | 현재 눌린 마우스 버튼 |
| `mouseButtonPressed[]` | poll 한 번 | 이번 poll에서 새로 눌린 버튼 엣지 |
| `mouseDeltaX/Y` | poll 한 번 | 마지막 poll 이후 마우스 이동량. 논리 픽셀 |
| `wheelDelta` | poll 한 번 | 휠 노치 누적량 |
| `mouseNdcX/Y` | 마지막 위치 | 창 중심 0, 모서리 ±1인 정규화 좌표. y는 위쪽 양수 |

좌표는 OS 배율과 무관하게 논리 픽셀을 씁니다.
Win32는 `GetDpiForWindow`로 96 DPI 기준 배율을 나눠 좌표를 맞추고, Wayland는 논리 크기 기준 좌표를 씁니다.

### 2.2 키 집합과 플랫폼 매핑

입력 키는 카메라와 환경 조작에 필요한 고정 집합입니다.

```text
W, A, S, D, Space, Shift, C, Escape, 1, 2, 3, 4, Home, R
```

물리 키 위치 기준으로 매핑하므로 키보드 레이아웃에 따라 WASD가 달라지지 않습니다.

- **Wayland**: `wl_keyboard.key`가 보통 xkb 키코드(evdev + 8)이지만 일부 환경(WSLg 등)은 raw evdev를 보냅니다. `applyKeyState()`는 먼저 8을 뺀 evdev 코드로 매핑을 시도하고 실패하면 원본 코드를 다시 시도해 두 규약을 모두 흡수합니다. 이 방법은 매핑된 evdev 코드끼리 8 차이가 없을 때만 성립합니다. 기능 키(F1~F4 등)는 RightShift(54)·C(46)·F4(62)처럼 8 차이로 겹치기 쉬워(`F4`를 누르면 raw evdev에서 `RightShift`로 오인되어 카메라가 하강하던 문제) 기능 단축키로 쓰지 않고, 겹침이 없는 숫자 `1`~`4`(evdev 2~5)를 씁니다. `RightShift`도 매핑하지 않고 `Shift`는 왼쪽(42)만 씁니다.
- **Win32**: `WM_KEYDOWN`/`WM_KEYUP`의 가상 키 코드를 `'W'`, `VK_SPACE`, `VK_SHIFT` 계열, `'1'`~`'4'`, `VK_HOME` 등으로 매핑합니다.

같은 키가 이미 눌린 상태에서 반복 이벤트가 와도 `keyPressed`는 처음 눌림에서 한 번만 켜집니다.
따라서 1~4 같은 토글은 키를 누를 때 한 번만 반응합니다.

포커스를 잃으면 눌린 키를 모두 해제하고 커서 캡처도 풉니다.
Wayland는 `keyboardLeave`에서, Win32는 `GetForegroundWindow() != hwnd`일 때 처리합니다.
그래서 포커스를 잃은 동안 키가 눌린 채 남아 카메라가 계속 움직이는 문제를 막습니다.

### 2.3 커서 캡처

- **Wayland**: `zwp_pointer_constraints_v1_lock_pointer`와 `zwp_relative_pointer_v1`을 사용해 상대 이동을 받습니다. compositor가 이 확장을 지원하지 않거나 잠금 요청이 실패하면 캡처 상태만 켜고 포인터가 창 안에 있는 동안의 상대 이동으로 마우스 룩을 처리하며 경고를 남깁니다. 캡처 해제 시 마우스 버튼 상태와 델타를 비웁니다.
- **Win32**: 캡처 중에는 커서를 가두고 상대 이동을 누적합니다. 캡처하지 않은 상태에서도 버튼을 누르면 `SetCapture`로 창 밖에서 뗀 버튼 해제까지 받도록 처리합니다.

`C`는 캡처를 토글하고 `Escape`는 캡처를 해제합니다.
캡처 중이거나 우클릭을 누르면 마우스 이동이 카메라 회전으로 들어가고, 캡처 중이 아니고 우클릭도 없이 중클릭만 누르면 팬으로 들어갑니다.

---

## 3. handleFrameInput: 입력 라우팅

`Engine::handleFrameInput()`은 환경 단축키와 카메라 입력을 두 갈래로 처리합니다.

### 3.1 환경 단축키

`handleEnvironmentKeys()`는 카메라 컨트롤러 유무와 상관없이 먼저 실행됩니다.

| 키 | 동작 | 로그 |
|---|---|---|
| `1` | grid on/off 토글 | `environment: grid=on/off` |
| `2` | IBL on이면 skybox 모드 `procedural → cubemap → off` 순환, IBL off이면 `procedural ↔ off` 토글 | `environment: skybox=procedural/cubemap/off` |
| `3` | 환경 프리셋 순환 `Dark → Neutral → Scientific → Dark` | `environment: env=...` |
| `4` | 볼륨 전송 함수 프리셋 순환 `texel → blue-red → blackbody → grayscale → bone → soft-tissue → air → texel` (6-B3·6-C3) | `volume: tf=<name> state=queued` |
| `Home` | 카메라를 `eye=(0,3,10)`, `target=(0,0,0)`, `up=(0,1,0)`로 이동 | `camera framed (Home)` |
| `R` | 첫 프레임에 저장한 시작 카메라 자세로 복원하고 속도 배율을 1.0으로 초기화 | `camera reset (R): speed=1.0x` |

`initialCamera_`는 `handleEnvironmentKeys()`가 처음 호출될 때 현재 카메라 파라미터를 저장해 둔 것입니다.
그래서 `--camera-eye` 등 CLI로 정한 시작 자세도 `R`의 복원 대상이 됩니다.
`Home`은 CLI 시작 자세와 무관하게 고정된 기본 구도로 이동합니다.

환경 상태는 `skyboxMode_`, `gridEnabled_`, `environmentPreset_`, `gridScale_`에 저장되고, 매 프레임 `FrameContext::environment`로 Renderer에 전달됩니다.
볼륨 전송 함수 프리셋은 `volumeTransferPreset_`에 저장되고, 6-C3부터 실제 렌더링은 프레임 예산 안에서 LUT를 교체해 완료된 활성 `TransferFunctionModel`의 `texelColor` 플래그를 `FrameContext::volumeTransferTexelColor`로 전달합니다. `volumeTransferPreset_`은 요청 프리셋 라벨과 키 순환에 씁니다.
`skyboxMode_`의 시작값은 `--skybox procedural|cubemap|off`(기본 `cubemap`)이고, `--ibl off`이면 cubemap 요청은 경고와 함께 `procedural`로 폴백합니다.
`gridScale`은 실행 중 바꾸지 않고 `--grid-scale` 시작값만 씁니다.

### 3.2 캡처·선택

`CameraController`가 활성일 때 다음을 처리합니다.

- `C`가 눌리면 `window_->setCursorCaptured(!isCursorCaptured())`로 캡처를 토글합니다.
- `Escape`가 눌리면 캡처를 해제합니다.
- 좌클릭(`MouseButton::Left`)이 새로 눌리면 피킹을 수행합니다.

### 3.3 마우스 버튼과 휠 분배

`makeCameraInput()`은 `InputState`를 `renderer::CameraInput`으로 번역합니다.

```mermaid
flowchart TD
    A["InputState"] --> B{"캡처 중이거나 우클릭?"}
    B -->|"yes"| C["mouseDelta → lookDelta"]
    B -->|"no"| D{"중클릭?"}
    D -->|"yes"| E["mouseDelta → panDelta"]
    D -->|"no"| F["마우스 이동 무시"]
    A --> G{"우클릭?"}
    G -->|"yes"| H["wheelDelta → speedAdjustDelta"]
    G -->|"no"| I["wheelDelta → dollyDelta"]
    A --> J["W/S/A/D, Space/Shift → 이동 플래그"]
```

회전이 우선이고, 회전 중에는 팬이 들어가지 않습니다.
우클릭 휠은 속도 조정으로만 들어가고 돌리 이동과 같은 프레임에 겹치지 않습니다.

---

## 4. CameraController 동작

`CameraController::update(input, deltaSeconds)`는 다음 순서로 카메라를 갱신합니다.

1. **회전**: `lookDelta`가 있으면 `camera_.rotate(-dx * sensitivity, -dy * sensitivity)`를 호출합니다.
   - 오른쪽으로 움직이면 오른쪽을 보고, 위로 움직이면 위를 봅니다.
   - pitch는 `Camera::rotate()`가 ±89°로 제한하고 roll은 고정합니다.
2. **이동 기준축 재계산**: 회전 뒤 시선 `target - eye`로 forward를, `forward × up`으로 right를, `right × forward`로 trueUp을 만듭니다.
   - 시선이나 up이 퇴화하면 이동·팬을 건너뜁니다.
3. **팬**: 회전 델타가 없는 프레임에서만 `middle drag` 델타를 적용합니다.
   - 감도는 카메라와 target 사이 거리에 비례해 `viewDistance * panSensitivity`입니다.
   - 화면을 잡고 끄는 방향으로 카메라가 반대로 움직여 월드 이미지가 마우스를 따라옵니다.
4. **속도 조정 또는 돌리**:
   - `speedAdjustDelta`가 있으면 `pow(1.25, delta)`만큼 속도 배율을 곱하고 `[0.1, 10.0]`으로 자릅니다.
   - 없고 `dollyDelta`가 있으면 시선 방향으로 `dollyDelta * moveSpeed * speedMultiplier * 0.25`만큼 이동합니다.
5. **WASD·Space/Shift 이동**:
   - `deltaSeconds`가 0 이하이거나 비유한 값이면 이동을 건너뜁니다.
   - `forwardAmount`, `rightAmount`, `verticalAmount`를 합쳐 방향 벡터를 만들고 정규화합니다.
   - 대각선 이동도 같은 속도를 유지합니다.
   - 이동 거리는 `moveSpeed * speedMultiplier * deltaSeconds`입니다.

Engine은 `inputTimer_.elapsedMs()`로 프레임 간 시간을 구하되 `kMaxInputDeltaSeconds = 0.1`초로 상한을 둡니다.
최소화·일시 정지 뒤 복귀할 때 카메라가 크게 튀는 것을 막기 위해서입니다.
`inputTimer_`는 `handleFrameInput()`에서 매번 reset합니다.

### 4.1 기본값과 옵션

| 항목 | 기본값 | CLI |
|---|---:|---|
| 이동 속도 | 3.0 world units/s | `--camera-speed X` |
| 마우스 회전 감도 | 0.003 rad/logical px | `--camera-sensitivity X` |
| 팬 감도 | 0.002 (eye-target 거리 비율/px) | CLI 없음 |
| 속도 배율 범위 | 0.1x ~ 10.0x | 우클릭+휠 |
| 속도 조정 배율 | 휠 노치당 ×1.25 | 우클릭+휠 |
| 휠 돌리 이동 | 현재 속도로 0.25초 이동량 | 휠 |

`--camera-speed`와 `--camera-sensitivity`는 `camera on`에서만 유효하고, 벤치마크·stress처럼 키보드 입력을 주입하지 않는 실행에서는 옵션 검증에서 거부됩니다.
팬 감도는 Phase 3-A5 기본값인 0.002로 고정되어 있습니다.

---

## 5. 좌클릭 피킹

좌클릭이 새로 눌리면 `mouseNdcX/Y`로 월드 공간 선택 광선을 만듭니다.

```text
forward  = normalize(target - eye)
right    = normalize(forward × up)
trueUp   = right × forward
tanHalf  = tan(fovY / 2)
direction = normalize(forward + right * (ndcX * tanHalf * aspect) + trueUp * (ndcY * tanHalf))
```

`pickObject()`는 World의 `SceneProxy` 중 World 공간 오브젝트만 돌며 `bounds`와 광선의 교차를 검사합니다.
가장 가까운 교차를 선택해 `selectedObject_`에 월드 인덱스로 저장하고, 빈 곳을 클릭하면 선택을 지웁니다.
Clip 공간 회귀 오브젝트는 피킹 대상에서 제외됩니다.
선택은 로그와 `Engine::selectedObject()`로 읽을 수 있고, `unloadScene()` 때 초기화됩니다.
현재 선택된 오브젝트를 강조해서 그리는 렌더 경로는 아직 없습니다.

---

## 6. 카메라 값이 렌더링으로 이어지는 곳

`Engine::recordFrame()`은 프레임마다 카메라를 다시 계산해 Renderer에 넘깁니다.

```cpp
if (cameraEnabled_) {
    setAspectFromSize(camera_, target.extent.width, target.extent.height);
    view = camera_.view();
    projection = makeProjection(camera_, features_);
    cameraFrustum = math::Frustum::fromViewProjection(projection * view);
}
```

- **aspect 갱신**: 매 프레임 현재 swapchain extent로 aspect를 맞춥니다. 리사이즈 때 `updateCameraAspect()`도 별도로 호출하지만, 프레임 경로가 extent를 권위 값으로 다시 맞춥니다.
- **perspective**: `camera.projection()`이 `Projection{matrix()}`로 원근 행렬을 만듭니다.
- **orthographic** (`--view 2d`): eye-target 거리와 FOV로 화면 높이를 정해 직교 투영을 만듭니다.
- **projection off**: 단위 행렬을 사용해 뷰 공간 좌표를 그대로 clip 공간으로 보냅니다.
- **camera off**: `Engine` 생성 시 캐시한 `cachedView_`, `cachedProjection_`, `cachedFrustum_`을 그대로 씁니다. 이 경우 입력은 로그만 되고 화면에는 반영되지 않습니다.

계산한 `view`와 `projection`은 `FrameContext`에 들어가 `FrameUniforms` set 0으로 ScenePass에 전달됩니다.
frustum은 `Renderer::cull()`의 World 공간 오브젝트 컬링에 쓰입니다.
`cameraPosition`은 `inverse(view)`의 원점 변환으로 구해 `FrameUniforms`에 넣고, sky·grid 셰이더도 같은 역변환으로 카메라 위치를 얻습니다.
5-D2부터 이 월드 공간 카메라 위치가 프래그먼트 셰이더의 시점 벡터 `V = normalize(cameraPosition - worldPos)`에 쓰여, 카메라를 WASD·마우스로 움직일 때 금속 재질의 IBL 반사 방향과 하이라이트가 같은 프레임에 갱신됩니다. 정적 IBL 큐브맵·BRDF LUT·descriptor set은 다시 만들지 않고 `FrameUniforms::cameraPosition`과 view 행렬만 매 프레임 갱신됩니다.

벤치마크에서는 키보드 대신 `--camera-motion none|move|rotate|zoom`으로 측정 프레임마다 `Camera::move/rotate/zoom`을 직접 호출합니다.
이 경로는 `apps/sandbox/camera_setup.cpp`에 있으며 입력 처리와 분리되어 있습니다.
주입 자체의 평균 비용은 `camera motion cost` 로그로 따로 남습니다.

---

## 7. 한계

- 키보드·마우스 입력 키 집합이 카메라·환경 조작용으로 고정되어 있습니다. 텍스트 입력, 게임패드, 키 리바인딩 UI는 없습니다.
- 선택 상태는 저장·로그만 하고 화면 강조나 편집에는 쓰지 않습니다.
- Wayland의 포인터 잠금 불가 환경에서는 마우스 룩이 포인터가 창 안에 있을 때만 동작합니다.
- 벤치마크·stress 모드에서는 카메라 컨트롤러를 만들지 않습니다.

---

## 8. 핵심 코드

| 파일 | 역할 |
|---|---|
| [`src/nxt/platform/input/input_device.hpp`](../../../src/nxt/platform/input/input_device.hpp) | `InputState`, `Key`, `MouseButton` |
| [`src/nxt/platform/backends/linux/wayland_input.cpp`](../../../src/nxt/platform/backends/linux/wayland_input.cpp) | Wayland 키 매핑, 포인터 캡처·상대 이동 |
| [`src/nxt/platform/backends/windows/win32_window.cpp`](../../../src/nxt/platform/backends/windows/win32_window.cpp) | Win32 키·마우스·DPI·캡처 처리 |
| [`src/nxt/renderer/camera/camera.hpp`](../../../src/nxt/renderer/camera/camera.hpp), [`camera.cpp`](../../../src/nxt/renderer/camera/camera.cpp) | Camera 파라미터 검증, move·rotate·zoom, view·projection |
| [`src/nxt/renderer/camera/projection.hpp`](../../../src/nxt/renderer/camera/projection.hpp) | 원근 투영 계약과 행렬 |
| [`src/nxt/renderer/camera/camera_controller.cpp`](../../../src/nxt/renderer/camera/camera_controller.cpp) | Free Fly 입력 적용 순서와 속도·감도 |
| [`src/nxt/engine/engine.cpp`](../../../src/nxt/engine/engine.cpp) | `pumpFrame()`, `recordFrame()` |
| [`src/nxt/engine/engine_input.cpp`](../../../src/nxt/engine/engine_input.cpp) | `handleFrameInput()`, `handleEnvironmentKeys()`, 카메라 입력 번역·픽킹 |
| [`apps/sandbox/camera_setup.cpp`](../../../apps/sandbox/camera_setup.cpp) | CLI 카메라 옵션·벤치마크 카메라 동작 주입 |
