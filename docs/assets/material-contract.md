# 재질 계약

4-B1이 고정한 CPU 재질 서술(`MaterialDesc`)과 GPU 재질 표현의 경계를 설명한다.
GPU 쪽 구현(descriptor set, 파이프라인 캐시)은 4-B2 소관이다.

## 1. 소유와 수명

| 계층 | 타입 | 소유자 |
|---|---|---|
| CPU 서술 | `assets::MaterialDesc` | `engine::MaterialRegistry` (`AssetLoader`가 위임) |
| CPU 핸들 | `assets::MaterialHandle` | 앱이 보관 |
| 게시용 스냅샷 | `engine::MaterialSnapshot` | 게시 시점에 `SceneProxy`로 복사 |
| GPU 표현 | descriptor set · push constant | renderer (4-B2) |

`MaterialHandle`은 `HandleManager`가 공급하는 세대 핸들이다.
슬롯을 재사용할 때 세대가 올라가므로 해제된 핸들은 `find()`에서 거부된다.
`MaterialRegistry::find()`가 돌려주는 포인터는 다음 `add()`/`destroy()`까지만 유효하다.

재질 서술은 게시 시점(`Engine::addObject()`·`AssetLoader::pumpMeshes()`)에 스냅샷으로 복사한다.
그래서 게시된 `SceneProxy`는 재질을 해제한 뒤에도 안전하고, 재질 수명은 씬 전환과 연동하지 않는다.

## 2. 필드와 단위

| 필드 | 타입 | 단위·범위 | 설명 |
|---|---|---|---|
| `name` | `std::string` | — | 식별용. 렌더링에 쓰지 않는다 |
| `baseColorFactor` | `float[4]` | 선형(linear) RGBA, 각 0~1 | 색과 알파. 알파는 불투명 렌더링에서 쓰지 않는다 |
| `metallic` | `float` | 0~1 | 4-B3 셰이딩 입력. 금속은 diffuse를 끄고 F0를 base color로 쓴다 |
| `roughness` | `float` | 0~1 | 4-B3 GGX 셰이딩 입력. 셰이더에서 최소 0.04로 clamp한다 |
| `baseColorTexture` | `assets::TextureHandle` | — | 무효면 단색으로 그린다 |

`baseColorFactor`는 **선형** 값이다. sRGB로 인코딩된 값을 넣으면 결과가 밝아진다.

## 3. 색 공간

변환 지점을 한 곳으로 고정한다 (4-B1 확정).

```text
baseColorFactor (linear) ─┐
                          ├─ 셰이더에서 곱셈 (linear)
baseColorTexture (sRGB) ──┘   ↑ sampler가 sample 시 linear로 변환
                                    ↓
                          스왑체인 (B8G8R8A8Srgb)이 출력에서 linear→sRGB 인코딩
```

- 텍스처: `baseColorTexture`는 sRGB 형식으로 업로드한다.
  Vulkan 샘플러가 읽을 때 자동으로 linear로 변환한다.
- factor: 이미 linear이므로 변환하지 않는다.
- 출력: 스왑체인이 sRGB 형식을 우선 선택하므로(`B8G8R8A8Srgb`) 하드웨어가 인코딩한다.
  셰이더에 `pow(1.0/2.2)` 같은 명시 변환을 넣지 않는다.
- sRGB 스왑체인을 쓸 수 없는 환경에서는 출력이 어두워진다.
  대체 경로가 필요해지면 그때 셰이더 변환을 한 곳에 추가한다.

## 4. 해석 규칙

`SceneObject::material`이 유효하면 재질의 `baseColorFactor`·`baseColorTexture`·`metallic`·`roughness`를 쓴다.
`SceneObject::color`·`texture`는 무시한다.

| 상황 | 결과 |
|---|---|
| 재질 핸들 무효 | `SceneObject.color`·`texture` 사용, metallic 0, roughness 1 |
| 재질 핸들 만료(stale) | 위와 같은 폴백 + `WARN` 로그 |
| 재질 텍스처 핸들 무효 | 재질 factor 단색. 텍스처 sampling 생략(`params.x = 0`) |
| 재질 텍스처 업로드 전 | 1x1 흰색 fallback을 묶고 sampling 생략. 업로드 완료 후 실제 텍스처 |

같은 메시에 재질 두 개를 붙이면 `baseColorFactor`와 텍스처가 다르므로 결과가 달라진다.
재질별로 descriptor set이나 파이프라인을 새로 만들지 않는다 (§5 참고).

## 5. GPU 표현

descriptor set은 두 층이고, 재질 수와 무관하게 고정이다.

| set | binding | 내용 | 갱신 시점 |
|---|---|---|---|
| 0 | 0 | 프레임 공통 uniform (카메라 행렬·조명·ambient, 256바이트) | 레인 슬롯에 프레임마다 `memcpy` |
| 1 | 0 | `baseColorTexture` (combined image sampler) | 텍스처 업로드 직후 한 번 |

- set 0은 `passes/frame_uniforms.hpp`의 `FrameUniforms`이며 `view`·`projection`·`viewProjection`·
  `lightDirection`·`lightColor`·`cameraPosition`·`ambient`를 담는다. 슬롯은 `kFrameUniformSlots`개를 두고
  `frameIndex % kFrameUniformSlots`로 고른다. 레인을 다시 쓰는 시점에는 그 레인의 이전 제출이
  fence로 끝나 있으므로 in-flight 제출과 경쟁하지 않는다.
  정점·프래그먼트 셰이더가 모두 set 0과 push constant를 읽으므로(4-B3), descriptor set layout의
  binding stage와 pipeline layout의 push constant range를 `VertexFragment`로 선언한다.
- set 1은 `texture_sampler.hpp`의 `kBaseColorTextureSet`이며, 텍스처 업로드가 set을 한 번 기록하면
  프레임 중에는 bind만 한다.
- 재질 스칼라(`baseColorFactor`·`metallic`·`roughness`)와 사용 여부·공간 플래그는 push constant로
  넘긴다. 파이프라인 키에는 재질 상태를 넣지 않으므로 파이프라인은 정점 배치와 부착물 형식 조합으로만
  늘어난다.

## 6. 노멀 입력

- `assets::CpuVertex`는 `position`(12바이트) + `texCoord`(8바이트) + `normal`(12바이트) = 32바이트다.
- GPU 정점 배치는 `position`=location 0, `texCoord`=location 1, `normal`=location 2이며 stride는 32다.
- glTF `NORMAL`이 없으면 로더가 CPU 메시 생성 시점에 삼각형마다 flat normal을 만들어 넣고 `WARN`을 한 번 남긴다.
- 노멀은 정규화해 보존한다. 길이가 0인 값은 기본값 `(0, 0, 1)`을 유지한다.
- 정점 셰이더는 `transpose(inverse(mat3(view * model)))`로 노멀을 뷰 공간으로 변환해 프래그먼트로 넘기고,
  프래그먼트 셰이더가 Lambert diffuse와 GGX specular에 쓴다 (4-B3). normal map은 쓰지 않는다.

## 7. 방향광과 셰이딩 (4-B3)

- `engine::DirectionalLight`(`scene/light.hpp`)가 방향·색·세기·ambient를 소유하며 `Engine`이
  `directionalLight()`/`setDirectionalLight()`로 노출한다.
- `Engine::recordFrame()`이 방향을 뷰 공간으로 변환하고 `color * intensity`를 최종 광원 색으로 만들어
  `FrameContext` → `FrameUniforms`로 복사한다. ambient는 상수로 함께 전달한다.
- 셰이더는 Lambert diffuse(`baseColor * (1 - metallic) / PI`)와 Schlick-GGX specular를 선형 공간에서
  계산하고, 상수 ambient를 더해 출력한다. tone mapping·IBL·그림자는 범위 밖이다.
- `--lighting off`는 최종 광원 색을 0으로 만들어 직접광을 끄고 ambient만 남긴다.

## 8. 범위 밖

- glTF 파일의 `pbrMetallicRoughness` factor를 읽어 재질을 자동 생성하는 경로.
  입력 채널은 프로그래밍 API(`Engine::createMaterial`)다.
- 투명·알파 정렬. 모두 불투명으로 그린다.
