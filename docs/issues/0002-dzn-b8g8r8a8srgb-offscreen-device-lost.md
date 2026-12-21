# dzn이 B8G8R8A8_SRGB offscreen 렌더 패스에서 디바이스를 잃는 문제

> 발견일: 2026-12-15  상태: 엔진 회피 적용 (2026-12-21, dzn 26.3.1·26.3.2 재현)
> 영향 범위: WSLg의 기본 Vulkan ICD `dzn`(Mesa Dozen, Vulkan-on-D3D12)에서
> `--multipass on`(4-A4) 경로. 직접 그리는 기본 경로는 같은 드라이버에서 정상이다.
> lavapipe(llvmpipe)에서는 재현하지 않는다.
> 엔진은 offscreen을 RGBA 회피 형식으로 고르고 형식별 파이프라인을 만들며,
> dzn에서 렌더 루프 중 인스턴스 버퍼를 할당할 때 생기는 추가 장치 손실은
> 첫 프레임 전 슬롯 사전 할당으로 피한다. 샌드박스 기본값은 `--multipass on`이다.
> 관련 이슈: [0001](0001-dzn-d32-sfloat-depth-clear.md) — 같은 드라이버에서 특정 형식의
> render pass clear만 실패한 사례.

## 1. 증상

4-A4의 다중 패스 경로(`--multipass on`: 씬을 transient offscreen 이미지에 그리고
카피 패스로 swapchain에 옮김)로 첫 프레임을 제출한 뒤 디바이스가 제거된다.

```text
[12:52:22] [INFO][Graphics][Vulkan] physical device selected: Microsoft Direct3D12 (Intel(R) Arc(TM) Graphics) (IntegratedGpu) family=0
[12:52:22] [INFO][Graphics][Vulkan] swapchain created: images=4 extent=1280x720 format=B8G8R8A8Srgb present=Fifo
[12:52:22] [INFO][Renderer][Passes] graph order: scene,copy
D3D12: Removing Device.
[12:52:23] [WARN][Graphics][Vulkan] D3D12 device removed (VK_ERROR_DEVICE_LOST)
...
sandbox: .../vulkan.hpp:6734: void vk::resultCheck(Result, ...): Assertion `result == Result::eSuccess' failed.
```

- 종료 코드 134(SIGABRT). 첫 제출 뒤 발생하며 한 프레임도 완료되지 않는다.
- validation layer는 켜져 있지만 이 과정에서 VUID/ERROR 로그가 나오지 않는다.
- `--multipass off`(swapchain에 직접 그림)는 같은 드라이버·같은 바이너리에서 정상 종료한다.

## 2. 환경

| 항목 | 값 |
|---|---|
| OS | WSL2 + WSLg (Wayland, `DISPLAY=:0`) |
| ICD | `dzn` (Mesa Dozen, `DRIVER_ID_MESA_DOZEN`) |
| 드라이버 버전 | Mesa 26.3.1 (kisak-mesa PPA), Vulkan API 1.2.363 |
| GPU 장치 | Microsoft Direct3D12 (Intel(R) Arc(TM) Graphics) — WSLg GPU 가상화 |
| 빌드 | GCC, Debug (validation layer ON) |
| 화면 | 1280x720, swapchain `B8G8R8A8Srgb`, images=4, Fifo |
| 대조 환경 | llvmpipe (`VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json`) |

## 3. 재현

```bash
./build/gcc/apps/sandbox/sandbox --content tests/fixtures \
  --mesh texture/uv_quad.gltf --mesh texture/uv_quad_jpeg.gltf --mesh texture/uv_quad.gltf \
  --benchmark --warmup 10 --frames 5 --capture-frame 14 --log-level info --multipass on
```

`--multipass off`로 바꾸면 같은 조건에서 정상 종료하고 캡처까지 완료한다.

## 4. 원인 분석

### 4.1 커맨드 스트림 이분

각 실험은 임시 배선 변경으로만 확인했고, 실험 뒤 배선은 원래대로 되돌렸다.
일부 실험은 그래프의 layout 가정과 어긋나 validation 오류를 동반하므로
"디바이스 로스트 발생 여부"만 판정에 썼다.

| 실험 | dzn 결과 |
|---|---|
| `--multipass off` (swapchain에 직접 그림) | 정상 |
| llvmpipe에서 `--multipass on` | 정상, validation 오류 0 |
| copy 연산 포함 (blitImage) | 디바이스 로스트 |
| copy 연산을 copyImage로 교체 | 디바이스 로스트 |
| copy 연산 제거 (배리어·present만 유지) | 디바이스 로스트 |
| 씬 패스를 clear만 하는 빈 render pass로 교체해 offscreen에 적용 | 디바이스 로스트 |
| offscreen 이미지 형식을 `R8G8B8A8Srgb`로 임시 변경 | **로스트 없음** |
| acquire semaphore 대기 단계에서 `Transfer` 제외 | 디바이스 로스트 |

offscreen 형식을 바꾼 실험에서는 파이프라인이 swapchain 형식으로 만들어져 있어
draw에서 형식 불일치 validation 오류가 나지만, 디바이스 로스트는 발생하지 않았다.
즉 차이는 드로우 내용이 아니라 **첨부 이미지의 형식**이다.

### 4.2 범위 좁히기

- 같은 `B8G8R8A8Srgb`라도 swapchain 이미지(직접 경로)로는 clear·드로우·present가 정상이다.
- 일반 이미지로 만든 같은 형식의 offscreen을 색 부착물로 쓰면, 드로우가 없어도
  (clear만 하는 빈 render pass) 디바이스를 잃는다.
- `R8G8B8A8Srgb` 일반 이미지는 같은 render pass 구성에서 디바이스를 잃지 않는다.

정리하면 **B8G8R8A8_SRGB 일반 이미지의 render pass 사용**만 실패한다.
B8G8R8A8_SRGB에 대한 render pass clear/렌더는 Vulkan 명세상 정상 사용이고
validation layer도 오류를 보고하지 않으므로, dzn의 D3D12 변환 경로 문제로 판단한다.
0001의 `D32_SFLOAT` 깊이 clear 문제와 같은 부류다.
다만 드라이버 내부의 정확한 원인은 확정하지 않았다.

### 4.3 배제한 것

| 의심 | 근거 |
|---|---|
| blit/copy 명령 | 연산 교체·제거 모두 동일하게 실패 |
| acquire 대기 단계 | `Transfer`를 빼도 동일하게 실패 |
| 드로우 수·셰이더 | 드로우 없는 빈 render pass에서도 실패 |
| present 자체 | 직접 경로는 같은 present를 정상 수행 |
| transient 풀의 이미지 생성 | 같은 생성 경로의 깊이 이미지와 흰색 텍스처는 정상. 형식만 바꾸면 정상 |
| validation layer | 오류 로그가 없고, llvmpipe에서는 같은 커맨드 스트림이 오류 없이 통과 |

## 5. 회피

엔진이 실제로 적용한 회피는 다음과 같다 (2026-12-21).

- `offscreenColorFormatFor()`가 swapchain이 BGRA U/SRGB이면 offscreen 색 부착물을
  같은 U/SRGB 성질의 RGBA 형식으로 고른다. `ScenePass`·`EnvironmentPass`는
  swapchain 형식과 offscreen 형식의 파이프라인을 각각 만들어 기록 시
  `target.colorFormat`으로 고른다.
- `CopyPass`는 `copyImage`를 유지한다. 대신 offscreen으로 그리는 scene·sky·grid
  셰이더가 최종 출력의 R/B를 맞바꾸고 clear 색도 맞바꿔, raw copy 결과가 BGRA
  swapchain에 올바르게 표시되도록 한다. dzn에서 `blitImage`로 같은 변환을 하려는
  경로는 같은 device lost를 재현했다.
- dzn에서 렌더 루프 중 4-D2 인스턴스 버퍼를 새로 할당하면 장치가 제거되는 사례가
  추가로 확인됐다. `InstanceUploader::reserveAll()`로 인스턴싱이 켜진 렌더러는
  첫 프레임 전에 슬롯 버퍼를 미리 준비한다.
- 샌드박스 기본 실행은 `--multipass on`으로 되돌렸다.

Mesa 26.3.1과 26.3.2 모두에서 같은 증상이 재현됐다. 따라서 현재 환경에서는 위
회피가 필요하다.

llvmpipe에서 다중 패스를 비교할 때는 다음 ICD를 쓴다.

```bash
VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json \
  ./build/gcc/apps/sandbox/sandbox ... --multipass on
```

## 6. 검증

llvmpipe와 dzn, Debug + validation ON에서 확인했다.

| 실행 | 결과 |
|---|---|
| llvmpipe `--multipass off/on` 캡처 비교 | 해시 `e027870bfbe3b281`, PPM identical, validation 오류 0 |
| dzn 26.3.2, 기본 데모(8개+바닥), `--multipass on` | `result status=ok`, device lost 없음 |
| `ctest -L default` | 통과 |

## 7. 후속

- 드라이버 수정 여부는 확인하지 않았다. 최소 재현은 §3의 명령이고,
  핵심 차이는 §4.1·4.2의 표다: B8G8R8A8_SRGB 일반 이미지를 색 부착물로 쓰는
  render pass 한 번으로 재현 여부를 가를 수 있다.
- dzn 또는 llvmpipe가 아닌 실하드웨어 Vulkan에서 4-A4 경로를 한 번 확인한다.
- 드라이버가 수정되거나 다른 환경에서 정상이 확인되면 이 문서를 갱신한다.

## 8. 참고: 업스트림 조사 (2026-12-15)

이 증상과 정확히 일치하는 Mesa 이슈는 찾지 못했다. 검색 범위 안에서 발견한 것은
인접 영역의 수정뿐이다.

- `dzn: Respect attachment view formats during render-pass resolve`
  (Mesa MR 46979, 2026-12-01~02): resolve 시 실제 리소스 형식을 조회하도록 수정.
  view 형식과 이미지 형식이 다를 때의 문제로, 본 이슈(이미지=뷰=B8G8R8A8_SRGB)와는
  조건이 다르다.
- `dzn: Fix color clears for extended-usage and mutable images`
  (2026-12-02~03): color clear가 뷰 형식이 아닌 이미지 형식으로 RTV를 만들던 문제 수정.
  이것도 확장 사용·mutable 이미지의 clear 조건이다.

둘 다 설치된 Mesa 26.3.1(2026-11-18 릴리스)보다 뒤에 들어간 커밋이라 현 환경에
포함되지 않았을 가능성이 있다. 최신 Mesa에서 재현되는지 확인하는 것이 다음 단계다.
업스트림에 보고할 때는 §3의 명령과 §4.1의 이분 표가 최소 재현이 된다.
