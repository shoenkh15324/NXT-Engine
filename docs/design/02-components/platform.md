# 플랫폼 (Platform) 설계

운영체제와 창 시스템을 다루는 계층입니다.
엔진과 앱은 이 계층의 인터페이스만 보고, 뒤에서 어느 운영체제가 도는지 알 필요가 없습니다.

---

## 1. Window 인터페이스

`src/nxt/platform/window/window.hpp`의 `Window`가 계약입니다.
구현은 `platform/backends/<os>/`에 있고, 앱은 `createWindow(desc)`로만 창을 얻습니다.

| 메서드 | 하는 일 |
|---|---|
| `native()` | 그래픽스 표면을 만들 때 넘길 원시 핸들 묶음(HWND \| wl_surface, 연결 객체)을 반환합니다. |
| `width()` / `height()` | 그릴 영역의 **버퍼 픽셀** 크기입니다. 스왑체인을 만들 때 씁니다. |
| `pollEvents()` | 대기 중인 운영체제 이벤트를 처리합니다. 프레임마다 한 번 이상 불러야 창이 응답합니다. |
| `inputState()` | 마지막 `pollEvents()` 이후의 입력 상태를 **값으로 복사**해 반환합니다. |
| `setCursorCaptured(bool)` / `isCursorCaptured()` | 마우스 커서를 창에 가두거나 푸는 캡처(lock)를 요청·확인합니다. |

좌표 단위에 주의하세요.
크기는 버퍼 픽셀이지만, 마우스 이동량과 위치는 **논리 픽셀**입니다.
운영체제 배율이 달라도 감도가 같게 느껴지도록 백엔드가 논리 좌표를 넣습니다.

포인터 캡처는 백엔드마다 방식이 다릅니다.
Wayland는 `wp_pointer_constraints_v1` 잠금과 상대 포인터를 쓰고, Windows는 커서를 창 중앙에 가두고 다시 중앙으로 되돌리는 방식을 씁니다.
어느 쪽이든 캡처 중에는 마우스 이동이 회전 입력으로 들어갑니다.

---

## 2. 입력 상태 (InputState)

`src/nxt/platform/input/input_device.hpp`에 있습니다.
한 프레임에 한 번 `pollEvents()`가 갱신하고, 엔진은 그 값을 복사해 읽습니다.

- **키(Key)**: 물리 키 위치 기준 `W/A/S/D/Space/Shift/C/Escape/1/2/3/4/Home/R` 14개입니다.
  카메라 조작(`WASD`, `Space`/`Shift`, `C`)과 환경·볼륨 단축키(`1`~`4`, `Home`, `R`)에 쓰는 고정 집합입니다.
  레이아웃이 바뀌어도 같은 물리 키가 같은 값으로 들어갑니다.
- **마우스 버튼(MouseButton)**: 왼쪽(L), 오른쪽(R), 가운데(M).
  눌린 동안 유지되는 `mouseButtonDown`과, 이번 프레임에 새로 눌린 엣지 `mouseButtonPressed`로 나뉩니다.
- **누적량**: `mouseDeltaX/Y`(마우스 이동)와 `wheelDelta`(휠)는 프레임마다 0으로 돌아갑니다.
  눌린 버튼과 키는 누른 동안 유지됩니다.
- **마우스 위치**: `mouseNdcX/Y`에 마지막으로 보고된 위치를 창 기준 정규화 좌표(중심 0, 모서리 ±1)로 넣습니다.
  피킹 광선을 만들 때 씁니다.

버튼 상태는 포커스를 잃거나, 창 밖으로 나가거나, 캡처가 풀릴 때 함께 지워집니다.
눌린 채로 남는 버튼이 없게 하기 위해서입니다.

---

## 3. 백엔드

| 폴더 | 내용 |
|---|---|
| `src/nxt/platform/backends/linux/` | Wayland 백엔드. `wl_seat` 키보드/포인터, libdecor 장식(없으면 xdg-shell 폴백), 상대 포인터와 포인터 제약으로 캡처를 구현합니다. |
| `src/nxt/platform/backends/windows/` | Win32 백엔드. 메시지 루프(PeekMessage)로 키·마우스·휠을 처리하고, 드래그 중 `SetCapture`로 창 밖 릴리스를 받습니다. per-monitor DPI를 켜서 논리 픽셀 감도를 맞춥니다. |
| `src/nxt/platform/backends/linux/log_sink/`, `windows/log_sink/` | 로그 출력처(콘솔·파일) 구현입니다. |

두 백엔드 모두 같은 `InputState` 모양으로 이벤트를 번역하므로, 엔진 코드는 운영체제를 구분하지 않습니다.

---

## 4. 파일 시스템

`src/nxt/platform/filesystem/filesystem.hpp`는 콘텐츠 파일을 안전하게 읽는 함수들입니다.

- `isSafeRelativePath()`는 절대 경로, `..`, 드라이브 문자, 역슬래시를 거부합니다.
- `resolveContainedPath()`는 기준 폴더(root) 안에서만 경로를 정규화합니다.
- `readFile()`은 최대 바이트 수 안에서 파일을 읽어 바이트 배열을 돌려줍니다.

콘텐츠 경로는 항상 상대 경로로 받고, 기준 폴더 밖으로는 나갈 수 없습니다.

---

## 5. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/platform/window/window.hpp` | Window 인터페이스, WindowDesc |
| `src/nxt/platform/input/input_device.hpp` | Key, MouseButton, InputState |
| `src/nxt/platform/filesystem/filesystem.hpp` | 안전한 상대 경로 검사·파일 읽기 선언 |
| `src/nxt/platform/filesystem/filesystem.cpp` | 파일 시스템 구현 |
| `src/nxt/platform/backends/linux/` | Wayland 창·입력 백엔드 |
| `src/nxt/platform/backends/windows/` | Win32 창·입력 백엔드 |
