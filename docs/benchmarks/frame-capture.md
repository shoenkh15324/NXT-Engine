# 프레임 캡처·비교 절차 (3-D0-2)

> "보이는 결과가 같다"를 눈이 아니라 도구로 판정하는 절차다.
> 캡처는 색상만 저장한다.
> md 3-D0-2 부채).

## 측정 환경

| 항목 | 값 |
|---|---|
| 측정일 | 2026-12-15 |
| 호스트 | Linux (WSLg, Wayland) |
| GPU | llvmpipe (LLVM 21.1.8, 256 bits, Cpu) |
| 빌드 | GCC, C++20, Debug (`gcc` 프리셋, 검증 레이어 ON) |
| 해상도 / swapchain | 1280x720 / images=4, `B8G8R8A8Srgb`, present=Fifo |
| 콘텐츠 | `tests/fixtures`, `--mesh` 3개 (3-C4와 같은 배치) |
| 캡처 프레임 | 제시 프레임 14번째 (warmup 10 + 측정 5프레임 중 5번째) |

기본값 변경 이력: 4-A4에서 `--multipass`가 추가됐고(기본 off), 4-A5에서 skybox/grid가 기본 on이 되고 시작 카메라가 기준면 위로 올라갔다.
아래 해시는 2026-12-15 현재 기본값 기준이다. `fabfefa8b3733c9e`는 그 이전 기본값(환경 없음, 카메라 높이 y=0)의 해시로, phase3-baseline 등 역사 문서에 남아 있다.

## 캡처

```bash
BIN=build/gcc/apps/sandbox/sandbox
COMMON="--content tests/fixtures \
  --mesh texture/uv_quad.gltf --mesh texture/uv_quad_jpeg.gltf --mesh texture/uv_quad.gltf \
  --benchmark --warmup 10 --frames 5 --capture-frame 14 --log-level info"

# PPM + 캡처 JSON + 해시 로그
$BIN $COMMON --capture out.ppm --capture-json out.json --frame-hash
```

- `--capture-frame N`: 제시 완료로 센 N번째 프레임 (warmup 포함 전체 기준)
- `--capture <경로>`: PPM(P6) 저장
- `--frame-hash`: 해시만 로그에 출력
- `--capture-json <경로>`: `{features, fixtureHash, frameHash, width, height, format}` JSON

캡처 JSON 예시 (기본 설정):

```json
{"features":"culling=on depth=on transform=on camera=on projection=on view=perspective control=off profiler=on multipass=off skybox=on grid=on env=dark gridScale=1","fixtureHash":"67c068dca69c4258","frameHash":"f98c72d6fd4fcf94","width":1280,"height":720,"format":4}
```

## 비교

```bash
python3 tools/compare_frames.py a.ppm b.ppm                      # 완전 일치 판정
python3 tools/compare_frames.py a.ppm b.ppm --tolerance 2 --max-diff-ratio 0.001
```

종료 코드: 0=일치, 1=불일치, 2=사용법/입력 오류.

## 판정 결과

| 비교 | 기대 | 해시 A (기본) | 해시 B | 차이 픽셀 | 도구 exit |
|---|---|---|---|---|---|
| 같은 설정 2회 | 동일 | `f98c72d6fd4fcf94` | `f98c72d6fd4fcf94` | 0 / 921600 | 0 |
| culling on/off | 동일 | `f98c72d6fd4fcf94` | `f98c72d6fd4fcf94` | 0 / 921600 | 0 |
| multipass on/off | 동일 | `f98c72d6fd4fcf94` | `f98c72d6fd4fcf94` | 0 / 921600 | 0 |
| depth on/off | 상이 | `f98c72d6fd4fcf94` | `1b98d58cb8150b8c` | 30271 / 921600 (3.28%) | 1 |
| transform on/off | 상이 | `f98c72d6fd4fcf94` | `ffee31418e0455f8` | 95373 / 921600 (10.35%) | 1 |
| skybox on/off | 상이 | `f98c72d6fd4fcf94` | `7f6d043a858bbee9` | 866705 / 921600 (94.04%) | 1 |
| grid on/off | 상이 | `f98c72d6fd4fcf94` | `fc514dee2292483f` | 112592 / 921600 (12.22%) | 1 |

- 컬링을 꺼도 화면 밖 오브젝트만 늘므로 보이는 결과는 같습니다.
- 다중 패스 경로도 직접 그린 경로와 픽셀 단위로 같습니다 (4-A4 증명, 4-A5 환경 포함).
- 깊이를 끄면 겹친 메시의 앞뒤가 draw 순서로 정해져 일부 픽셀이 달라집니다.
- 변환을 끄면 배치가 무시되어 세 메시가 원점에 겹칩니다.
- 여덟 실행 모두 검증 레이어 오류(VUID/ERROR) 0건입니다.
- `--capture-frame 660`(`--benchmark` 기본 구간 60+600 미만 아님)은 파서에서 거부되고 종료 코드 1을 냅니다.

## 한계

- 색상만 캡처한다.
  깊이 on/off 판정은 색상 차이로 한다.
- bin은 포함하지 않는다.
- 캡처 누락은 ERROR 로그로만 보고한다 (non-zero 종료는 3-D2).
