# 텍스처 입력 계약 (2-B1)

> [phase2.md](../roadmap/phase2.md) 2-B1의 산출물이다.
> 2-B2 · 2-B3는 이 계약을 바꾸지 않고 구현했고, 2-B4가 이 위에서 비용을 측정한다.
> 계약을 바꿔야 하면 이 문서, fixture, `texture_contract.hpp`, fixture manifest를 같은 커밋에서 갱신한다.
> - 계약 코드: `src/nxt/assets/texture/texture_contract.hpp` - CPU 픽셀: `src/nxt/assets/types/cpu_image.hpp` - 디코더: `src/nxt/assets/image/image_decoder.hpp/.cpp` - glTF 이미지 참조: `src/nxt/assets/gltf/gltf_texture.hpp/.cpp` - GPU 업로드·연결: `src/nxt/renderer/texture/texture_upload.hpp/.cpp`, `src/nxt/renderer/texture/texture_sampler.hpp` - fixture: `tests/fixtures/texture/`, `tests/nxt/assets/texture/texture_fixture_manifest.hpp` - fixture 생성기: `tools/make_texture_fixtures.py` - 계약 검증: `tests/nxt/assets/texture/texture_contract_test.cpp`, `texture_loader_test.cpp`

## 1. 범위

2-B는 파일 픽셀을 GPU 이미지로 옮겨 UV로 샘플링하는 경계를 검증한다.
2-B1은 그중 **CPU 픽셀 형식과 파일 참조 범위**를 고정한다.

- glTF가 참조하는 **base color 텍스처 하나**만 읽는다.
- PNG와 JPEG를 지원한다.
- glTF 이미지 저장 위치는 외부 파일, base64 `data:` URI, bufferView 세 가지다.
- 픽셀은 항상 **RGBA8**로 펼친다.
- 색 데이터는 **sRGB**, 일반 수치 데이터는 **Linear**로 구분한다.
- mipmap은 2-B2에서 만들며, 이 문서는 밉 생성 전 원본 밉 0만 다룬다.

조명·PBR·normal map·투명도 정렬은 2-B 범위 밖이다([phase2.md](../roadmap/phase2.md) §5).

## 2. 측정 환경

| 구분 | 값 |
|---|---|
| 성능 판정 | [gltf-input-contract.md](gltf-input-contract.md) §2와 같은 환경 |
| 정확성 | WSL2 Ubuntu 24.04, GCC 13.3, `gcc` |
| 디코딩 위치 | worker. 메인 스레드는 완료된 결과만 소비한다 |
| 파일 캐시 | warm / cold를 구분해 기록 |
| 통계 | 요청 자체를 표본으로 삼는다. 최초 로딩을 워밍업과 함께 버리지 않는다 |

decode 시간은 헤더 검사와 픽셀 디코딩을 포함하며, 파일 읽기는 `readNs`로 분리한다.

## 3. 지원 표

### 3.1 파일 형식

| 형식 | 지원 | 비고 |
|---|---|---|
| PNG | O | 비인터레이스·인터레이스 모두 stb가 처리 |
| JPEG | O | baseline/progressive |
| GIF·BMP·TGA·DDS·KTX2 | X | `unsupported_format` |
| 16-bit PNG | O | stb 8-bit 경로로 16→8bit 감축(상위 바이트) |
| CMYK JPEG | X | 디코더가 변환하지 못하면 `malformed_image` |

### 3.2 glTF 이미지 참조

| 항목 | 지원 | 비고 |
|---|---|---|
| `images[i].uri` 외부 상대 경로 | O | glTF 파일 디렉터리 기준. `.png`/`.jpg`/`.jpeg`만 |
| `images[i].uri` base64 `data:` | O | `image/png`, `image/jpeg` |
| `images[i].bufferView` | O | `mimeType` 필수 |
| `http(s)`·`file` URI | X | `unsupported_uri_scheme` |
| `baseColorTexture` | O | `texCoord`는 0만. `texture_transform`은 X |
| `metallicRoughnessTexture`·normal·occlusion·emissive | X | `unsupported_material_feature` |
| 한 메시의 primitive마다 다른 base color 텍스처 | X | `unsupported_material_feature` |

메시가 base color 텍스처를 참조하지 않으면 텍스처 요청은 `no_texture_reference`로 끝난다.
이는 오류가 아니라 **단색 대체**를 뜻하며, renderer는 `baseColorFactor`만 사용한다(2-B3).
자동 1x1 대체 텍스처를 만들지 않는다.

> 구현 참고: renderer는 텍스처 없는 오브젝트도 같은 pipeline layout으로 그리기 위해 내부에 1x1 흰색 텍스처를 하나 둔다.
> 이는 binding을 채우는 용도이며, `useTexture = 0` push constant로 프래그먼트가 sampling을 생략하므로 실패 대체 텍스처가 아니다.
> 이미지 로드가 실패한 경우에도 대체 텍스처를 만들지 않는다.

### 3.3 채널 변환

| 입력 | 출력 RGBA8 |
|---|---|
| R8 | R,G,B 복제, A=255 |
| RGB8 | 그대로, A=255 |
| RGBA8 | 그대로 |
| 회색+알파 | RGB 복제, A 유지 |
| 팔레트 PNG | stb가 RGBA로 전개 |
| 16-bit | 상위 바이트로 8-bit 감축 |

- 알파는 보존하지만 2-B는 알파 블렌딩을 하지 않는다.
  `alphaMode`는 OPAQUE만 지원한다.
- premultiply·dithering·채널 스위즐은 하지 않는다.
- 디코딩 단계에서 감마 변환을 하지 않는다.

### 3.4 크기 상한

| 항목 | 값 | 의미 |
|---|---|---|
| 이미지 파일 | 16 MiB | `maxFileBytes` |
| 가로·세로 | 2048 | `maxDimension` |
| 전체 픽셀 | 4,194,304 | `maxPixels` |
| 디코딩 바이트 | 16 MiB | `maxDecodedBytes` = `maxPixels * 4` |
| 문서당 이미지 | 8 | `maxImagesPerDocument` |

상한은 **픽셀 할당 전에** 헤더(`stbi_info`)로 검사한다.
초과는 `size_limit_exceeded`로 끝나며 부분 이미지를 만들지 않는다.

## 4. 색 공간

| 용도 | `TextureColorSpace` | `TexturePixelFormat` |
|---|---|---|
| base color | `Srgb` | `Rgba8Srgb` |
| 일반 수치 데이터(후속) | `Linear` | `Rgba8Linear` |

- 8-bit sRGB 값은 파일 바이트를 **그대로** 보존한다.
  디코딩에서 선형화하지 않는다.
- sRGB 해석은 `TexturePixelFormat`과 2-B2의 이미지 format, 2-B3의 sampler가 담당한다.
  2-B3 구현은 base color에 `R8G8B8A8Srgb`, 선형 수치에 `R8G8B8A8Unorm`을 쓰며, sRGB image를 읽을 때 Vulkan이 자동으로 선형화한다.
  셰이더에서 `pow`를 하지 않는다.
- PNG `gAMA`·`cHRM`·`iCCP` 청크는 읽지 않는다.
  색 관리는 엔진의 이미지 format이 결정한다.
- 일반 수치 데이터를 base color 경로로 읽지 않는다.
  요청이 색 공간을 명시한다.

## 5. UV 방향

- UV 원점은 **왼쪽 위**다(`kTextureUvOrigin == TopLeft`).
- 디코딩 시 세로 뒤집기를 하지 않는다(`kTextureFlipVertically == false`).
- `CpuImage::pixels`는 **행 우선**이며 첫 행이 이미지의 위쪽이다.
- base color 텍스처는 `TEXCOORD_0`만 쓴다(`kBaseColorTexCoord == 0`).
- 스케일·회전을 담는 `KHR_texture_transform`은 지원하지 않는다.

fixture `uv_quad.gltf`는 `(0,0)` UV를 위쪽 정점에, `(0,1)`을 아래쪽 정점에 둔다.
2-B3 런타임에서 이 fixture가 의도한 UV 격자로 표시되는 것을 확인했다.
세로 뒤집기는 하지 않으며, sampler의 V 주소 모드는 `Repeat`이다.

## 6. 실패와 대체 정책

- 텍스처 실패는 **텍스처 요청만** 실패시킨다.
  메시·기존 씬·GPU 자원은 바꾸지 않는다.
- 이미지가 없거나 손상되거나 너무 크면 자동 대체 텍스처를 만들지 않는다.
- 메시가 텍스처를 참조하지 않으면 `no_texture_reference`이며, renderer는 `baseColorFactor` 단색 경로를 쓴다.
  이 경우 엔진은 INFO 로그만 남긴다.
- 실제 로드 실패(`file_not_found`, `malformed_image`, `size_limit_exceeded` 등)는 ERROR 로그로 남기고, 해당 오브젝트만 단색으로 그린다.
- 실패는 요청 핸들, glTF 상대 경로(`sourcePath`), image·texture 인덱스, 오류 코드, 상세 문자열로 보고한다.
  `AssetManager::textureError()`가 같은 슬롯에 남는다.
- 같은 glTF를 다시 요청하면 새 텍스처 요청이다.
  이전 실패를 재사용하지 않는다.
- 언로드·취소 뒤 도착한 완료는 `stale completion`으로 폐기하고 오류로 세지 않는다.

## 7. 경로 기준

- 모든 경로는 저장소의 `content/` 루트 기준 상대 경로다.
- 절대 경로, `..`, 드라이브 문자, 역슬래시는 거부한다.
- 외부 이미지 URI는 퍼센트 디코딩한 뒤 glTF 파일 디렉터리 기준으로 해석한다 ([gltf-input-contract.md](gltf-input-contract.md) §5와 같은 규칙).
- `data:` URI는 base64만 허용한다.
- 외부 이미지 확장자는 `.png`, `.jpg`, `.jpeg` 중 하나여야 하며, 실제 시그니처와 선언 형식이 모두 같아야 한다.

## 8. 오류 분류와 검사 순서

### 8.1 검사 순서

| 순서 | 검사 | 대표 오류 |
|---|---|---|
| 1 | glTF 경로·확장자 | `file_not_found`, `unsupported_format` |
| 2 | glTF 파일 읽기·크기 | `file_not_found`, `file_too_large` |
| 3 | glTF 컨테이너·JSON·스키마 | `malformed_container`, `malformed_json`, `missing_required_field` |
| 4 | 확장· skins/animations | `unsupported_extension`, `unsupported_scene_feature` |
| 5 | primitive·재질·base color texture | `unsupported_material_feature` |
| 6 | 메시 primitive별 텍스처 일치, TEXCOORD_0 | `unsupported_material_feature`, `missing_required_field` |
| 7 | 이미지 참조 해석(uri·bufferView·mime) | `missing_image_source`, `unsupported_mime_type`, `unsupported_uri_scheme` |
| 8 | 외부 이미지 읽기·파일 크기 | `file_not_found`, `file_unreadable`, `file_too_large` |
| 9 | 이미지 헤더·차원 | `malformed_image`, `size_limit_exceeded` |
| 10 | 픽셀 디코딩 | `malformed_image` |
| 11 | 선언 MIME과 시그니처 일치 | `unsupported_format` |

이미지 참조 해석 단계의 오류는 glTF 메시 로딩을 실패시키지 않는다.
메시 요청은 성공하고, 같은 `GltfLoadResult::image`를 읽는 텍스처 요청이 오류를 보고한다.
단, glTF 문서 자체의 오류(1~6)는 메시와 텍스처 모두 실패한다.

### 8.2 오류 표

| 코드 | 문자열 | 범주 | 의미 | 대표 fixture |
|---|---|---|---|---|
| `None` | `none` | none | 성공 | `uv_quad`, data URI, bufferView, JPEG |
| `FileNotFound` | `file_not_found` | io | 이미지 파일이 없다 | `missing_image` |
| `FileUnreadable` | `file_unreadable` | io | 권한·IO 오류 | 단위 테스트 |
| `FileTooLarge` | `file_too_large` | budget | 파일 크기 상한 초과 | 단위 테스트 |
| `UnsupportedFormat` | `unsupported_format` | unsupported | PNG/JPEG가 아니거나 선언 형식과 다름 | `unsupported_image`, `uv_quad_mime_mismatch` |
| `UnsupportedUriScheme` | `unsupported_uri_scheme` | unsupported | `data:` 이외 스킴 | 단위 테스트 |
| `MalformedContainer` | `malformed_container` | container | data URI base64 오류 | 단위 테스트 |
| `MalformedJson` | `malformed_json` | schema | glTF JSON 오류 | glTF fixture |
| `MissingRequiredField` | `missing_required_field` | schema | 필수 필드 없음 | 단위 테스트 |
| `UnsupportedExtension` | `unsupported_extension` | unsupported | glTF 필수 확장 | glTF fixture |
| `UnsupportedSceneFeature` | `unsupported_scene_feature` | unsupported | skins·animations | glTF fixture |
| `UnsupportedMaterialFeature` | `unsupported_material_feature` | unsupported | baseColorTexture 외 재질 기능 | glTF fixture |
| `NoTextureReference` | `no_texture_reference` | reference | baseColorTexture 없음(단색 대체) | `untextured_quad` |
| `MissingImageSource` | `missing_image_source` | reference | uri도 bufferView도 없음 | 단위 테스트 |
| `ImageOutOfRange` | `image_out_of_range` | data | bufferView 범위·데이터 오류 | 단위 테스트 |
| `UnsupportedMimeType` | `unsupported_mime_type` | unsupported | mimeType이 PNG/JPEG가 아님 | 단위 테스트 |
| `MalformedImage` | `malformed_image` | image | 디코더가 내용을 해석하지 못함 | `corrupt_png` |
| `SizeLimitExceeded` | `size_limit_exceeded` | budget | 차원·픽셀·바이트 상한 초과 | `oversized_png` |

## 9. fixture 목록·해시·이용 조건

해시는 파일 바이트 전체의 **FNV-1a 64**다.
우발적 변경 감지가 목적이며 보안 용도가 아니다.
fixture는 테스트 전용이며 엔진 콘텐츠(`content/`)가 아니다.
경로는 `tests/` 기준 상대 경로다.
다시 만드는 방법은 `tools/make_texture_fixtures.py`다.

| 이름 | 경로 (`tests/` 기준) | 역할 | 바이트 | FNV-1a 64 | 기대 결과 | 이용 조건 |
|---|---|---|---|---|---|---|
| `uv_quad` | `fixtures/texture/uv_quad.gltf` | 입력 | 1859 | `0x3235d191730916cc` | 성공 | 외부 PNG·UV·색 공간 기준 |
| `uv_quad_buffer` | `fixtures/texture/uv_quad.bin` | 보조 | 92 | `0x08e71970602c1c47` | — | 쿼드 정점·UV·인덱스 |
| `uv_grid` | `fixtures/texture/uv_grid.png` | 보조 | 102 | `0xf77e8d36fe6c5c6e` | — | 4x2 RGBA 기준 픽셀 |
| `uv_grid_jpeg` | `fixtures/texture/uv_grid.jpg` | 보조 | 724 | `0x741aaddc54f33dd5` | — | 8x8 JPEG 기준 픽셀 |
| `uv_quad_data_uri` | `fixtures/texture/uv_quad_data_uri.gltf` | 입력 | 2006 | `0x9d6b19c110ac67b1` | 성공 | base64 data URI 이미지 |
| `uv_quad_buffer_view` | `fixtures/texture/uv_quad_buffer_view.glb` | 입력 | 2164 | `0xcfdbb313151fefba` | 성공 | GLB bufferView 이미지 |
| `uv_quad_jpeg` | `fixtures/texture/uv_quad_jpeg.gltf` | 입력 | 1859 | `0xbff8bc4abeb6843c` | 성공 | JPEG 디코딩 |
| `uv_quad_mime_mismatch` | `fixtures/texture/uv_quad_mime_mismatch.gltf` | 입력 | 2007 | `0x76accc94694c32d6` | `unsupported_format` | 선언 MIME과 실제 포맷 불일치 |
| `corrupt_png` | `fixtures/texture/corrupt_png.gltf` | 입력 | 1859 | `0x6a588cfe63cd891f` | `malformed_image` | PNG 헤더 손상 |
| `oversized_png` | `fixtures/texture/oversized_png.gltf` | 입력 | 1861 | `0xdd823add321f1ae3` | `size_limit_exceeded` | 4096x1, maxDimension 초과 |
| `unsupported_image` | `fixtures/texture/unsupported_image.gltf` | 입력 | 1859 | `0xddb60b810e7b5cc3` | `unsupported_format` | `.dds` 참조 |
| `missing_image` | `fixtures/texture/missing_image.gltf` | 입력 | 1859 | `0x71edc06b8bc8cfa8` | `file_not_found` | 이미지 파일 누락 |
| `untextured_quad` | `fixtures/texture/untextured_quad.gltf` | 입력 | 1640 | `0x7d4c502cfaf35042` | `no_texture_reference` | baseColorTexture 없음(단색 대체 정책) |
| `corrupt_png_bytes` | `fixtures/texture/corrupt.png` | 보조 | 16 | `0xff8ced9d673ca52c` | — | 손상 PNG 바이트 |
| `oversized_png_bytes` | `fixtures/texture/oversized.png` | 보조 | 16453 | `0x838f0e4fdfd8c7d6` | — | 4096x1 PNG 바이트 |
| `unsupported_dds` | `fixtures/texture/texture.dds` | 보조 | 16 | `0x6281f0859730c576` | — | 미지원 DDS 바이트 |

## 10. 2-B2 · 2-B3 구현 결과 (완료)

### 10.1 이미지 생성과 mipmap (2-B2)

- `CpuImage`를 host-visible staging에 채우고 buffer-to-image copy로 밉 0을 올린다.
- 이미지는 `Sampled | TransferDst | TransferSrc` usage로 만든다.
  밉 체인은 이전 밉을 blit 원본으로 읽고, 밉이 하나뿐인 이미지도 최종 `ShaderReadOnlyOptimal` 전이 전에 `TransferSrcOptimal`을 거치기 때문이다.
- `Rgba8Srgb`는 `R8G8B8A8Srgb`, `Rgba8Linear`는 `R8G8B8A8Unorm` image format으로 매핑한다.
- 업로드는 fence로 완료를 기다린 뒤 image view를 만들고, staging·command buffer·fence를 파괴한다.

### 10.2 Sampler와 descriptor (2-B3)

| 항목 | 구현 |
|---|---|
| Sampler | mag/min `Linear`, mipmap `Linear`, U/V `Repeat`, anisotropy·compare 없음 |
| Descriptor layout | set 0, binding 0, `CombinedImageSampler`, fragment 단계 |
| Descriptor set | 텍스처마다 1개. 업로드 직후 한 번만 기록하고 이후 갱신하지 않음 |
| Descriptor pool | 자유롭게 free할 수 있는 pool. 텍스처 해제 시 set을 반환 |
| Pipeline layout | 두 TrianglePass pipeline이 같은 set 0 layout을 공유 |
| 텍스처 없는 오브젝트 | 1x1 흰색 binding filler + `useTexture = 0` |
| 수명 | sampler·set layout·pool > descriptor set. set layout은 그 layout을 쓰는 pipeline보다 오래 산다. |

`GltfImageRef::samplerIndex`는 glTF sampler를 해석하는 데 쓰지만, 2-B는 base color 텍스처 하나에 고정 sampler(`kBaseColorSampler`)를 쓴다.
샘플러별 분기는 2-B 범위 밖이다.

### 10.3 셰이더 연결

- 정점 입력: `location 0` position, `location 1` `TEXCOORD_0`.
- push constant: `mat4 transform` + `vec4 color` + `vec4 params` (총 96바이트).
  `params.x`가 `useTexture`이며 vertex 단계에서 flat varying으로 프래그먼트에 전달한다.
- 프래그먼트: `layout(set = 0, binding = 0) uniform sampler2D baseColorTexture`.
  `useTexture > 0.5`일 때만 `texture()`를 호출하고 `baseColorFactor`에 곱한다.
- UV는 뒤집지 않는다.
  sRGB image는 Vulkan이 자동 선형화한다.

### 10.4 런타임 검증

Debug 빌드는 검증 레이어를 자동으로 켠다.
저장소 fixture로 아래를 확인했다.

```bash
# PNG 텍스처
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture \
  --mesh uv_quad.gltf --texture uv_quad.gltf \
  --benchmark --warmup 120 --frames 60 --log-level info

# 서로 다른 텍스처 두 개 (PNG + JPEG)
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture \
  --mesh uv_quad.gltf --mesh uv_quad.gltf \
  --texture uv_quad.gltf --texture uv_quad_jpeg.gltf \
  --benchmark --warmup 120 --frames 60 --log-level info
```

- 텍스처마다 `gpu texture ready ... set=0x...`가 서로 다른 set 값으로 출력된다.
- `draws=2`, `textures=2`이며 `Validation Error`는 0건이다.
- `untextured_quad.gltf`와 `missing_image.gltf`는 각각 INFO/WARN, ERROR/WARN으로 구분되고 화면은 `baseColorFactor` 단색이 된다.

## 11. 2-B4 측정 결과

비용 측정은 [phase2-b4.md](../benchmarks/phase2/phase2-b4.md)에 정리했다.
4x2와 1024x1024의 밉 체인 메모리, worker decode·업로드 지연, 로딩/정적 프레임 p95를 비교한다.

- 2-B4 측정 당시에는 `uploadBytesPerFrame`이 4 MiB라 2048x2048(staging 16 MiB)이 정책상 거부됐다.
  이후 기본 업로드 예산을 16 MiB/프레임으로 늘려 최대 입력(2048x2048)까지 허용한다.
  `TextureUploadLimits::bytesPerUpload`도 16 MiB로 같은 상한을 쓴다.
- 요청 반환은 디코딩 크기를 기다리지 않고, CPU 이미지 메모리는 in-flight 한도로 제한된다.
  두 계약은 `tests/nxt/assets/texture/async_texture_loader_test.cpp`와 `tests/nxt/renderer/texture/texture_budget_test.cpp`로 고정했다.
- 작은/큰 텍스처와 로딩/정적 창의 프레임 p95 차이는 예산 안에서 유의미하지 않았다.
