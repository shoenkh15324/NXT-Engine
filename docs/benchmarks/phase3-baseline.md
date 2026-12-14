# Phase 3 기준선 (3-D4)

> 측정일: 2026-12-13 (3-A~3-D 측정 문서 종합)
>
> 이 문서는 [phase3.md](../roadmap/phase3.md) 3-D4의 산출물이다. Phase 3의 지원 범위,
> 게이트 A·B·C 판정, 성능·메모리 기준선, 부채 등록부와 Phase 4·7 인계 조건을 한곳에 고정한다.
> 개별 측정의 원본은 [phase3-a4.md](phase3-a4.md), [phase3-b4.md](phase3-b4.md),
> [phase3-c4.md](phase3-c4.md), [phase3-d3.md](phase3-d3.md), [frame-capture.md](frame-capture.md)에 있다.

---

## 0. 한눈에 보는 결론

| 게이트 | 판정 | 근거 |
|---|---|---|
| A — 3D 카메라 | ✅ 통과 | 뷰 행렬·이동/회전/줌·입력 계약 (phase3-a4.md) |
| B — 원근 투영 | ✅ 통과 | FOV/aspect/near/far 계약과 깊이 정밀도 (phase3-b4.md) |
| C — 변환·깊이 | ✅ 통과 | 변환/깊이/컬링 on/off 비용과 draw 수 (phase3-c4.md) |

핵심 한 줄: **"3D 카메라·투영·변환·깊이·컬링의 기본값(transform on, depth on,
culling on, near 0.1 / far 100)은 16.7ms 예산의 11% 안쪽에서 올바른 배치·가림·가시 집합을
만들며, 같은 명령이 같은 해시를 재현한다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux (WSLg) |
| GPU | llvmpipe (LLVM 20.1.2, 256 bits, Cpu) — Vulkan 소프트웨어 래스터라이저 |
| 정확성 빌드 | GCC Debug (`gcc` 프리셋, 검증 레이어 ON) |
| 성능 빌드 | GCC RelWithDebInfo (`gcc-bench` 프리셋, 검증 레이어 OFF) |
| 해상도 / swapchain | 1280x720 / images=4, `B8G8R8A8Srgb` |
| 콘텐츠 | `tests/fixtures` 메시 3개 (3-C4와 같은 배치), fixture 해시 `67c068dca69c4258` |
| 회귀 콘텐츠 | `--objects 100000` 클립 공간 월드 (draws 65025) |

fixture 해시는 메시·텍스처 glTF 파일 바이트와 경로의 FNV-1a 해시이다 (참조 .bin은 미포함, §8 부채).

> Phase 1 기준선([phase1-baseline.md](phase1-baseline.md))은 RTX 4060/MSVC 환경이다.
> 이 문서의 절대 시간과 직접 비교하지 않는다. 비교하는 것은 draw 수와 해시뿐이다.

---

## 2. 지원 범위와 기본값

지원하는 것:

- 3D 카메라: eye/target/up으로 뷰 행렬, `move`/`rotate`/`zoom`(FOV 10~120°·pitch ±89° 클램프)
- 원근 투영(FOV·aspect·near/far 검증) + 비교용 정사영(`--view 2d`)
- 월드→뷰→프로젝션 변환, `LESS` 깊이 테스트+쓰기 (`D32_SFLOAT_S8_UINT`)
- 프러스텀 컬링(AABB), 메시 단위 배치 변환 토글
- 재현 CLI: 절대 카메라(`--camera-eye/target/up`), `--scene`, `--upload-bytes`, 워커 수,
  프레임 캡처/해시, 전체 벤치마크 JSON 리포트

하지 않는 것: 조명·재질·그림자(Phase 4), 다중 패스/렌더 그래프(Phase 4),
GPU 구동(Phase 5), 궤도 카메라·정사영 UI 조작(7-A 후보), 물리(Phase 7-C).

기본값 (전부 `RenderFeatures` 단일 정의, `describeRenderFeatures`로 한 줄 출력):

| 항목 | 기본값 | 근거 |
|---|---|---|
| 배치 변환 | **on** | off는 배치를 무시해 오브젝트가 겹친다 (phase3-c4.md §3.1) |
| 깊이 테스트·쓰기 | **on** (`LESS`) | off는 draw 순서가 가림을 정한다 (phase3-c4.md §3.2) |
| 프러스텀 컬링 | **on** | draws 3 → 2. 화면 밖 오브젝트 수에 비례해 이득 (phase3-c4.md §3.3) |
| 투영 방식 | **원근** | 2D와 비용이 같고 원근이 제품 기본 화면이다 (phase3-d3.md §3.1) |
| near / far | **0.1 / 100** | 측정 씬 6.0~7.5m에서 분해능 0.021~0.033mm, far에서 11.9mm |
| 카메라 이동 속도 / 감도 | **3.0 단위/s / 0.003 rad/px** | 3-A5 CLI 기본값 |
| 업로드 예산 | **4MiB/프레임 (`--upload-bytes 0`)** | 이 씬에서는 무차이 (phase3-d3.md §3.4) |

---

## 3. 게이트 판정

### 게이트 A — 3D 카메라 (3-A)

- 뷰 행렬이 eye/target/up 계약을 통과하고, move/rotate/zoom이 클램프 범위 안에서 동작합니다.
- 카메라 행렬 갱신 비용과 입력 비용은 phase3-a4.md에서 측정했습니다.
- 판정 근거: [phase3-a4.md](phase3-a4.md), `Camera`/`CameraController` 단위 테스트.

### 게이트 B — 원근 투영 (3-B)

- FOV·aspect·near/far 검증과 Vulkan 클립 공간 매핑이 계약대로 동작합니다.
- 깊이 정밀도는 near 0.1 / far 100에서 측정 씬 기준 0.021~0.033mm입니다.
- 판정 근거: [phase3-b4.md](phase3-b4.md), 투영 단위 테스트.

### 게이트 C — 변환·깊이 (3-C)

| 스위치 | draws (on → off) | gpu p50 (on → off) |
|---|---|---|
| 배치 변환 | 2 → 3 | 1.723ms → 1.854ms |
| 깊이 | 2 → 2 | 1.802ms → 1.759ms |
| 컬링 | 2 → 3 | 1.806ms → 1.829ms |

- 비용 차이는 변환·깊이 연산 자체가 아니라 화면에 들어오는 오브젝트 수에서 옵니다.
- 판정 근거: [phase3-c4.md](phase3-c4.md) §3~§5.

---

## 4. 성능·메모리 요약 (3-D3, 3회 중앙값)

| 설정 | draws | cpu p50 | gpu p50 | peak CPU | peak GPU |
|---|---:|---:|---:|---:|---:|
| base3d | 2 | 0.221ms | 1.644ms | 208B | 316B |
| view2d | 2 | 0.223ms | 1.683ms | 208B | 316B |
| cammove | 2 | 0.228ms | 1.747ms | 208B | 316B |
| workers1 | 2 | 0.188ms | 1.731ms | 208B | 316B |
| upload1m | 2 | 0.231ms | 1.750ms | 208B | 316B |
| mesh1 | 1 | 0.198ms | 1.757ms | 0B | 108B |
| objects100k | 65025 | 6.676ms | 32.748ms | 0B | 4B |

상세와 명령은 [phase3-d3.md](phase3-d3.md) §2~§3을 따릅니다. objects100k의 예산 초과는
llvmpipe의 한계이며 기능 회귀가 아닙니다 (§6).

---

## 5. 화면 동일성

캡처 프레임(359번) 해시로 판정했습니다. 절차와 원본 해시는 [frame-capture.md](frame-capture.md),
비교 수치는 [phase3-d3.md](phase3-d3.md) §6을 따릅니다.

| 비교 | 프레임 해시 | 판정 |
|---|---|---|
| 기본 실행 2회 | `fabfefa8b3733c9e` 동일 | ✅ 재현 |
| culling off | `fabfefa8b3733c9e` | ✅ 동일 (화면 밖만 늘어남) |
| depth off | `7f5b5262d0de8086` | 의도대로 상이 (2.14% 픽셀) |
| transform off | `dab24756c8b3a81e` | 의도대로 상이 (5.87% 픽셀) |
| workers1 / upload1m | `fabfefa8b3733c9e` | ✅ 동일 |

---

## 6. 병목 판정

- **메시 3개 씬**: llvmpipe에서 제출 고정비가 지배적입니다. 투영 교체·카메라 이동·
  worker 수·업로드 예산을 바꿔도 비용이 편차 아래입니다 (phase3-d3.md §3).
- **100k 클립 월드**: gpu가 병목입니다 (32.7ms). 소프트웨어 래스터라이제이션 한계로,
  하드웨어 GPU 판정은 Phase 1 기준선(RTX 4060)을 따릅니다.
- **Phase 4로 넘기는 것**: 패스 그래프·재질·조명이 들어오면 병목 지형이 바뀝니다.
  이 기준선은 "단일 패스 + 카메라 행렬" 경로의 바닥값으로만 쓰고, 최적화 판정은
  Phase 4 측정으로 새로 합니다.

---

## 7. 입력 계약 (3-E 인계)

3-E가 재사용할 현재 입력 계약입니다. 전부 코드로 고정돼 있습니다.

| 항목 | 현재 계약 |
|---|---|
| 키 | 물리 위치 기준 W/A/S/D/C/Escape 6개 (`input_device.hpp`). 새 키 없음 |
| 이동 | WASD 시선 방향 이동, 기본 3.0 단위/s에 속도 배율(우클릭+휠 0.1x–10x) 적용 (`--camera-speed`) |
| 룩 | 우클릭 드래그 또는 캡처 중 마우스 이동, 기본 0.003 rad/논리 픽셀 (`--camera-sensitivity`), pitch ±89° 클램프, Roll 고정 |
| 캡처 | `C` 토글, `Esc` 해제. Free Fly에서는 레거시 대체 경로 |
| 휠 | 돌리 이동. 우클릭+휠은 속도 배율 조정 (구 FOV 줌 폐지) |
| 포커스 상실 | 눌린 키·버튼 전체 해제 + 캡처 해제 (Win32/Wayland 양쪽) |
| dt | 입력 적용 시 최대 0.1초로 클램프 (복귀 시 튐 방지) |
| 적용 조건 | `cameraControl`은 카메라 행렬 갱신 중 + 비대화형 모드 아님일 때만 |
| 마우스 버튼 | LMB·RMB·MMB (down/pressed). LMB는 선택 피킹, RMB는 룩, MMB는 팬. 마우스 위치 NDC도 기록 |

---

## 8. 부채 등록부

| 항목 | 상태 | 다음 단계 |
|---|---|---|
| 깊이 캡처 없음 (색상 해시로 대체) | 미구현 | Phase 4 offscreen 경로 |
| fixture 해시가 참조 .bin 미포함 | 부분 구현 | 콘텐츠 해시 확장 시 |
| 전수 clang-format 위반 16파일 | 부채 | 별도 포맷 정리 커밋. CI format 잡은 변경 구간만 검사 |
| GitHub CI 첫 실행 미확인 | 미확인 | PR 생성 시 판정 (windows Vulkan SDK, tsan 디스커버리) |
| TSan WSL2 빌드에 `setarch -R` 래퍼 필요 | 회피 중 | 디스커버리 포함 실행. CI tsan 잡 첫 실행으로 판정 |
| 이 환경(llvmpipe) 하드웨어 GPU 미측정 | 환경 한계 | Phase 4는 하드웨어 측정 병행 |
| 업로드 예산 효과 미측정 | 미측정 | 대용량 콘텐츠에서 |
| capture-json / report-json 이중 형식 | 유지 | 3-D2 리포트가 상위, capture-json은 해시 전용 |

---

## 9. Phase 4·7 인계

### Phase 4 착수 조건

- [x] 카메라·투영·변환·깊이 계약이 닫혔습니다 (§3 게이트 A·B·C).
- [x] 기준선을 같은 빌드·환경에서 다시 잴 수 있습니다 (§2 명령, JSON 원본은 `build/phase3-d3/raw/`).
- [x] 기존 10만 삼각형 모드를 회귀 비교용으로 유지합니다 (draws 65025, §4).
- [ ] `renderer/graph`, `material`은 아직 없고 Phase 4가 계약부터 신설합니다. `passes/render_pass.hpp`는 플레이스홀더뿐이며 패스 계약은 Phase 4가 신규 정의합니다 (전제 아님).
- 3-E1은 완료됐고, 남은 3-E2(회귀·문서)는 4-A와 병렬로 진행할 수 있습니다.

### Phase 7 착수 조건

- [x] 3D 변환·카메라 계약이 문서와 코드에 닫혔습니다 (§2, §7).
- [x] 씬 갱신 경로(`SceneProxy` 게시, 배치 변환 토글의 의미)가 고정됐습니다.
  `--transform off`는 배치 변환만 무시하고 glTF 노드 변환은 유지합니다.
- [x] 재현 수단이 있습니다: 절대 카메라 CLI, fixture 해시, 프레임 해시, 전체 JSON 리포트.
- [x] 입력 계약이 §7에 기록됐습니다. 단 7-A 착수는 3-E 완료를 전제로 합니다.
- [ ] 고정 스텝 시계·상태 해시·명령 저널은 7-B에서 새로 만듭니다 (여기서 만들지 않음).

---

## 10. 미해결

| 질문 | 결정 시점 | 현재 가정 |
|---|---|---|
| CI 첫 실행이 그린인가 | PR 생성 시 | 로컬 ASan/TSan/format(변경 구간) 통과. GitHub 실행으로 확정 |
| 전수 포맷 위반 16파일을 언제 정리하는가 | Phase 4 착수 전 | 별도 포맷 전용 커밋 |
| 하드웨어 GPU 기준선을 언제 다시 재는가 | Phase 4 | 이 환경은 llvmpipe 전용 |
| 휠 입력은 FOV인가 돌리인가 | 3-E1 | 돌리로 확정, 우클릭+휠은 속도 배율 (§7) |
