# 0001 — UI 라이브러리 결정 (7-A0)

## 결정
Dear ImGui(docking 후보, `v1.93.1`)를 외부 UI 라이브러리로 사용한다.
버전은 `FetchContent`로 고정하고, 라이브러리 타입은 `src/nxt/ui/backends/imgui/` 밖으로 노출하지 않는다.

## 비교 요약
| 후보 | 장점 | 단점 | 판정 |
|---|---|---|---|
| Dear ImGui (docking) | 즉시 모드, 도킹·패널·트리·표·곡선 위젯, C++ 통합 용이, 작은 의존성 | 상태 소유가 위젯별로 분산, 외부 백엔드 사용 시 RHI 우회 위험 | 채택 |
| Retained UI 직접 구현 | 완전한 제어 | 구현 비용 큼, 접근성·도킹·IME 부족 | 제외 |
| Qt / GTK | 풍부한 위젯 | 거대한 의존성, 엔진·렌더러 통합 비용 | 제외 |

## 경계
- `nxt::ui` 공개 헤더는 ImGui 타입을 포함하지 않는다.
- `renderer`는 `UiDrawData`만 소비하고 ImGui 헤더를 포함하지 않는다.
- 폰트 아틀라스·아이콘 텍스처는 `UiFontAtlas` → 기존 `TextureUploader` 경로로 업로드한다.
- UI 백엔드는 7-A0에서 최소 진단 창만 그리고, 실제 Editor 셸은 7-A2가 대체한다.

## 검증
- UI off 빌드에서 `NXT_USE_UI=OFF`로 `nxt_ui`와 `nxt_renderer`가 컴파일된다.
- UI on/off에서 3D 렌더 경로와 `graph order`의 차이는 UI 패스 존재 여부뿐이다.
