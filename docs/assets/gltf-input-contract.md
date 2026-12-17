# glTF 입력 계약 (2-A1)

> [phase2.md](../roadmap/phase2.md) 2-A1의 산출물이다.
> 2-A3 ~ 2-A7은 이 계약을 바꾸지 않고 구현한다.
> 계약을 바꿔야 하면 이 문서, fixture, `gltf_contract.hpp`, fixture manifest를 같은 커밋에서 갱신한다.
> - 계약 코드: `src/nxt/assets/gltf/gltf_contract.hpp` - fixture: `tests/fixtures/gltf/`, `tests/nxt/assets/gltf/gltf_fixture_manifest.hpp` - fixture 안내: `tests/fixtures/gltf/README.md` - 계약 검증: `tests/nxt/assets/gltf/gltf_contract_test.cpp`

## 1. 범위

2-A는 파일에서 읽은 **정적 삼각형 메시 하나**를 그리는 경계를 검증한다.
이 문서는 무엇을 읽고, 무엇을 성공으로 보며, 실패를 어떻게 분류할지 먼저 고정한다.

지원 범위는 다음과 같다.

- `.gltf`(JSON)와 `.glb`(이진 컨테이너)
- 외부 `.bin`, base64 `data:` URI, GLB BIN chunk
- `POSITION`(float32 `VEC3`, 필수), `TEXCOORD_0`(float32 `VEC2`, 선택, 2-B용 보존)
- 인덱스 없음, `UNSIGNED_SHORT`, `UNSIGNED_INT`
- `TRIANGLES`(`mode` 4)
- identity/TRS/matrix 노드 변환, 부모-자식 계층
- `baseColorFactor` 단색, `alphaMode` OPAQUE, `doubleSided` false
- - 2-B1부터 `baseColorTexture`(TEXCOORD_0, texCoord 0)를 허용한다.
  이미지 디코딩 계약은 [texture-contract.md](texture-contract.md)에 있다.

지원 밖 입력은 **요청 전체를 실패**시킨다.
일부 primitive나 속성만 조용히 생략하지 않는다.

## 2. 측정 환경

| 구분 | 값 |
|---|---|
| 성능 판정 | Windows 11 build 26300, AMD Ryzen 7 9800X3D, NVIDIA RTX 4060, 드라이버 617.14, MSVC 19.50, `msvc-bench` (RelWithDebInfo) |
| 정확성·TSan | WSL2 Ubuntu 24.04, Intel Core Ultra 7 155H, GCC 13.3, `gcc` / `gcc-tsan` |
| 해상도 / swapchain | 1280x720 / images=3 |
| present | immediate (FIFO는 참고값) |
| 깊이 | 기존 depth image·depth test 재사용 |
| 카메라 | 고정 view/projection. clip-space 고정 프러스텀을 대체 |
| 워밍업 | 60프레임 |
| 통계 창 | 600프레임, p50 / p95 |
| fps | 실제 프레임 수 / 측정 경과 시간 |
| 파일 캐시 | warm / cold를 구분해 기록 |

성능 판정은 Release/RelWithDebInfo에서만 한다.
Debug와 검증 레이어는 정확성 검증에 쓴다.
2-A7은 실제 측정 세션의 CPU·GPU·드라이버·컴파일러·파일 캐시·콘텐츠 해시를 함께 기록한다.
측정 환경이 바뀌면 기준선을 다시 잡는다.

## 3. 지원 표

### 3.1 컨테이너와 버퍼

| 항목 | 지원 | 비고 |
|---|---|---|
| `.gltf` | O | JSON + 외부/내장 버퍼 |
| `.glb` | O | JSON chunk + BIN chunk 1개 |
| 외부 파일 URI | O | glTF 파일 디렉터리 기준 상대 경로 |
| base64 `data:` URI | O | `application/octet-stream`, `application/gltf-buffer` |
| GLB BIN chunk | O | `uri` 없는 buffer 0 |
| `http(s)`·`file` URI | X | `unsupported_uri_scheme` |
| 다중 BIN chunk | X | `malformed_container` |

### 3.2 인덱스

| 항목 | 지원 | 비고 |
|---|---|---|
| 인덱스 없음 | O | 비인덱스 draw 경로 |
| `UNSIGNED_SHORT` | O | |
| `UNSIGNED_INT` | O | |
| `UNSIGNED_BYTE` | X | Vulkan 코어에 uint8 인덱스 타입이 없다. `unsupported_component_type` |

### 3.3 정점 속성

| 속성 | 지원 | 비고 |
|---|---|---|
| `POSITION` | O (필수) | float32 `VEC3` |
| `TEXCOORD_0` | O (선택) | float32 `VEC2`, 2-B 입력을 위해 보존. 없으면 0으로 채운다 |
| `NORMAL` | O (선택) | float32 `VEC3`, 4-B1 입력. 정규화해 보존하고 없으면 로더가 flat normal을 만들어 넣는다 |
| `TANGENT`, `COLOR_0` | X | `unsupported_attribute` |
| `JOINTS_0`, `WEIGHTS_0` | X | 스키닝 제외 |
| `TEXCOORD_1` 이상, 기타 | X | `unsupported_attribute` |

### 3.4 primitive와 변환

| 항목 | 지원 | 비고 |
|---|---|---|
| `mode` 4 (`TRIANGLES`) | O | |
| points/lines/strip/fan | X | `unsupported_primitive_mode` |
| identity | O | 변환 없음 |
| TRS | O | translation/rotation/scale |
| matrix | O | 4x4, 음수 행렬식은 거부 |
| matrix + TRS 동시 | X | `invalid_node_transform` |
| 비유한(NaN/Inf) 값 | X | `invalid_node_transform` |
| skins, animations, morph targets | X | `unsupported_scene_feature` |

### 3.5 재질

| 항목 | 지원 | 비고 |
|---|---|---|
| `baseColorFactor` | O | 단색 |
| `baseColorTexture` | O (2-B1) | `TEXCOORD_0`만, texCoord 0 |
| `metallicRoughnessTexture`·`normalTexture`·`occlusionTexture`·`emissiveTexture` | X | `unsupported_material_feature` |
| 텍스처 참조마다 다른 이미지·sampler 조합(같은 메시 안) | X | `unsupported_material_feature` |
| `alphaMode` MASK/BLEND | X | `unsupported_material_feature` |
| `doubleSided: true` | X | `unsupported_material_feature` |
| `KHR_texture_transform` | X | `unsupported_material_feature` |

이 표는 glTF 파일이 담을 수 있는 재질 기능의 수용 여부다.
엔진이 런타임에 쓰는 CPU 재질 서술(`MaterialDesc`)·핸들·색 공간 규칙은
[material-contract.md](material-contract.md)에 정리한다.

## 4. 전체 실패 정책

- 어떤 `GltfError`든 요청 전체를 실패시킨다.
  부분 메시를 만들지 않는다.
- 검사 순서를 고정하고, **첫 오류 하나만** 보고한다.
- 실패한 요청은 기존 씬과 GPU 자원을 바꾸지 않는다.
- 오류는 요청 핸들, 콘텐츠 상대 경로, 오류 코드, 상세 문자열을 함께 보고한다.
- 같은 파일을 다시 요청하면 새 요청이다.
  이전 실패를 재사용하지 않는다.
- 언로드·취소 뒤 도착한 완료는 `stale completion`으로 폐기하고 오류로 세지 않는다.

## 5. 경로 기준

- 모든 경로는 저장소의 `content/` 루트 기준 상대 경로다.
- 절대 경로, `..`, 드라이브 문자, 역슬래시는 거부한다.
- 외부 URI는 퍼센트 디코딩한 뒤 glTF 파일 디렉터리 기준으로 해석한다.
- 정규화(canonical) 결과가 `content/` 아래가 아니면 `file_not_found`로 거부한다.
- `data:` URI는 base64만 허용한다.
  그 외 스킴은 `unsupported_uri_scheme`이다.
- 대소문자는 파일 시스템을 따른다.
  fixture는 모두 소문자다.

## 6. 오류 분류와 검사 순서

### 6.1 검사 순서

| 순서 | 검사 | 대표 오류 |
|---|---|---|
| 1 | 경로 정규화, 확장자 | `unsupported_format`, `unsupported_uri_scheme` |
| 2 | 파일 열기, 크기 | `file_not_found`, `file_unreadable`, `file_too_large` |
| 3 | 컨테이너 헤더·chunk | `malformed_container` |
| 4 | JSON 문법 | `malformed_json` |
| 5 | 필수 필드, `asset.version` | `missing_required_field`, `unsupported_version` |
| 6 | `extensionsRequired`, skins/animations/morph | `unsupported_extension`, `unsupported_scene_feature` |
| 7 | 선언 예산(정점·인덱스·노드·primitive·외부 참조) | `size_limit_exceeded`, `too_many_primitives` |
| 8 | primitive·속성·accessor type/component·재질 | `unsupported_*` |
| 9 | 메시 primitive별 base color 텍스처 일치·TEXCOORD_0 | `unsupported_material_feature`, `missing_required_field` |
| 10 | 외부 버퍼 참조 해석 | `file_not_found` |
| 11 | accessor 범위, stride, 인덱스 값 | `accessor_out_of_range`, `invalid_stride`, `index_out_of_range` |
| 12 | 노드 변환 | `invalid_node_transform` |
| 13 | 정점 0 | `empty_mesh` |
| 14 | base color 이미지 참조(2-B1, 메시 실패 없음) | `GltfImageRef::error` |

7번이 10번보다 먼저이므로, 선언한 정점 수가 상한을 넘는 fixture는 실제 버퍼 범위와 무관하게 `size_limit_exceeded`로 끝난다.

### 6.2 오류 표

| 코드 | 문자열 | 범주 | 의미 | 대표 fixture·검증 |
|---|---|---|---|---|
| `None` | `none` | none | 성공 | 정상 fixture 3종 |
| `FileNotFound` | `file_not_found` | io | 파일 또는 외부 참조가 없다 | `missing_input`, `missing_external_buffer` |
| `FileUnreadable` | `file_unreadable` | io | 권한·IO 오류 | 2-A3 단위 테스트 |
| `FileTooLarge` | `file_too_large` | budget | 파일 크기 상한 초과 | 2-A3 단위 테스트 |
| `UnsupportedFormat` | `unsupported_format` | unsupported | `.gltf`/`.glb`가 아니다 | `unsupported_format.obj` |
| `UnsupportedUriScheme` | `unsupported_uri_scheme` | unsupported | `data:` 이외 스킴 | 2-A3 단위 테스트 |
| `MalformedContainer` | `malformed_container` | container | GLB 헤더·chunk 오류 | `corrupt_container.glb` |
| `MalformedJson` | `malformed_json` | schema | JSON 문법 오류 | `corrupt_json.gltf` |
| `MissingRequiredField` | `missing_required_field` | schema | 필수 필드 없음 | 2-A3 단위 테스트 |
| `UnsupportedVersion` | `unsupported_version` | schema | `asset.version`이 2.x가 아님 | 2-A3 단위 테스트 |
| `UnsupportedExtension` | `unsupported_extension` | unsupported | `extensionsRequired` 미지원 | `unsupported_extension.gltf` |
| `UnsupportedSceneFeature` | `unsupported_scene_feature` | unsupported | skins·animations·morph | 2-A3 단위 테스트 |
| `UnsupportedPrimitiveMode` | `unsupported_primitive_mode` | unsupported | `mode` != 4 | `unsupported_mode.gltf` |
| `UnsupportedAttribute` | `unsupported_attribute` | unsupported | POSITION/TEXCOORD_0/NORMAL 외 | `unsupported_attribute.gltf` |
| `UnsupportedAccessorType` | `unsupported_accessor_type` | unsupported | `VEC3`/`VEC2`/`SCALAR` 불일치 | 2-A3 단위 테스트 |
| `UnsupportedComponentType` | `unsupported_component_type` | unsupported | float32/u16/u32 외 | `unsupported_index_type.gltf` |
| `UnsupportedMaterialFeature` | `unsupported_material_feature` | unsupported | baseColorTexture 외 텍스처·alpha·doubleSided | `unsupported_texture_reference.gltf` |
| `AccessorOutOfRange` | `accessor_out_of_range` | data | accessor가 bufferView 범위를 넘음 | `corrupt_accessor_range.gltf` |
| `InvalidStride` | `invalid_stride` | data | byteStride 정렬·크기 위반 | 2-A3 단위 테스트 |
| `IndexOutOfRange` | `index_out_of_range` | data | 인덱스 >= 정점 수 | 2-A3 단위 테스트 |
| `InvalidNodeTransform` | `invalid_node_transform` | data | matrix+TRS, 비유한 값, 음수 행렬식 | 2-A3 단위 테스트 |
| `EmptyMesh` | `empty_mesh` | data | primitive 또는 정점 0 | 2-A3 단위 테스트 |
| `TooManyPrimitives` | `too_many_primitives` | budget | primitive 수 상한 초과 | 2-A3 단위 테스트 |
| `SizeLimitExceeded` | `size_limit_exceeded` | budget | 정점·인덱스·노드 상한 초과 | `oversized_vertex_count.gltf` |

## 7. fixture 목록·해시·이용 조건

해시는 파일 바이트 전체의 **FNV-1a 64**다.
우발적 변경 감지가 목적이며 보안 용도가 아니다.
fixture를 수정하면 manifest와 이 표를 같은 커밋에서 갱신한다.
다시 만드는 도구는 저장소가 강제하지 않는다(`tests/fixtures/gltf/README.md`).

fixture는 테스트 전용이며 엔진 콘텐츠(`content/`)가 아니다.
경로는 `tests/` 기준 상대 경로다.

| 이름 | 경로 (`tests/` 기준) | 역할 | 바이트 | FNV-1a 64 | 기대 결과 | 이용 조건 |
|---|---|---|---|---|---|---|
| `triangle_indexed` | `fixtures/gltf/triangle_indexed.gltf` | 입력 | 1862 | `0xadc092326887a0c5` | 성공 | 2-A3 정점·인덱스·UV·AABB 기준값, 2-A5 표시, 2-A6 로딩 표본 |
| `triangle_indexed_buffer` | `fixtures/gltf/triangle_indexed.bin` | 보조 | 66 | `0xce97a150f966627e` | — | 외부 버퍼 경로·범위 검증 |
| `triangle_normal` | `fixtures/gltf/triangle_normal.gltf` | 입력 | 2094 | `0xe41e8de2f2dc2f3e` | 성공 | 4-B1 NORMAL accessor 경로, 노멀 방향 기준값 |
| `triangle_normal_buffer` | `fixtures/gltf/triangle_normal.bin` | 보조 | 102 | `0x25af364d72b73d7b` | — | NORMAL 포함 외부 버퍼 |
| `triangle_embedded` | `fixtures/gltf/triangle_embedded.gltf` | 입력 | 1728 | `0xd060550f344c01e2` | 성공 | data URI·비인덱스 경로 |
| `triangle_glb` | `fixtures/gltf/triangle.glb` | 입력 | 1920 | `0x8eeafbb8e0e1c267` | 성공 | GLB 컨테이너·BIN chunk |
| `corrupt_json` | `fixtures/gltf/corrupt_json.gltf` | 입력 | 30 | `0x951e20f5932486f8` | `malformed_json` | JSON 문법 오류 |
| `corrupt_container` | `fixtures/gltf/corrupt_container.glb` | 입력 | 12 | `0xa54b70022ffc17cb` | `malformed_container` | GLB magic·길이 오류 |
| `corrupt_accessor_range` | `fixtures/gltf/corrupt_accessor_range.gltf` | 입력 | 1335 | `0x217082aec566de10` | `accessor_out_of_range` | accessor가 bufferView를 넘음 |
| `unsupported_mode` | `fixtures/gltf/unsupported_mode.gltf` | 입력 | 1862 | `0xc3e345c6f514955c` | `unsupported_primitive_mode` | `TRIANGLE_STRIP` |
| `unsupported_extension` | `fixtures/gltf/unsupported_extension.gltf` | 입력 | 1986 | `0x62da53f6eb23c4f9` | `unsupported_extension` | `extensionsRequired` |
| `unsupported_attribute` | `fixtures/gltf/unsupported_attribute.gltf` | 입력 | 2232 | `0x0b5e12770685da96` | `unsupported_attribute` | `JOINTS_0` |
| `unsupported_index_type` | `fixtures/gltf/unsupported_index_type.gltf` | 입력 | 1963 | `0x057caa4fed9c0a51` | `unsupported_component_type` | uint8 인덱스 |
| `unsupported_format` | `fixtures/gltf/unsupported_format.obj` | 입력 | 28 | `0xe2f946b065b2ae47` | `unsupported_format` | `.obj` 입력 |
| `missing_external_buffer` | `fixtures/gltf/missing_external_buffer.gltf` | 입력 | 1860 | `0x5d0ff097ff394140` | `file_not_found` | 외부 `.bin` 누락 |
| `oversized_vertex_count` | `fixtures/gltf/oversized_vertex_count.gltf` | 입력 | 1867 | `0xba080f573882117f` | `size_limit_exceeded` | 예산 검사가 범위 검사보다 먼저 |
| `unsupported_texture_reference` | `fixtures/gltf/unsupported_texture_reference.gltf` | 입력 | 1848 | `0xe725b0ee4044da84` | `unsupported_material_feature` | `normalTexture` |
| `textured_missing_image` | `fixtures/gltf/textured_missing_image.gltf` | 입력 | 2079 | `0xba5283fae168fec2` | 성공 | 2-B1 `baseColorTexture` 참조. 이미지 누락은 텍스처 요청에서 보고 |
| `missing_input` | `fixtures/gltf/missing_input.gltf` | 입력 | — | — | `file_not_found` | 최상위 경로 누락 |

## 8. 프레임·업로드 예산

| 항목 | 값 | 정의·측정 |
|---|---|---|
| frame p95 (CPU/GPU) | ≤ 8.0 ms | 정적 2메시, 워밍업 60프레임 뒤 600프레임 p95 |
| frame max | ≤ 25.0 ms | 같은 측정 창의 단일 프레임 최댓값 |
| 로딩 중 frame p95 | ≤ 12.0 ms | 요청 제출 ~ GpuReady 구간을 포함한 창 |
| upload bytes/frame | ≤ 16 MiB | staging → GPU 복사 바이트 |
| uploads/frame | ≤ 4 | GpuReady로 게시하는 메시·텍스처 수 |
| in-flight uploads | ≤ 4 | fence 완료를 기다리는 업로드 수 |
| upload CPU/frame | ≤ 1.0 ms | 명령 기록 포함 |
| parse p95 | ≤ 100 ms | 1 MiB 이하 fixture, warm cache, worker 시간 |
| request → CpuReady p95 | ≤ 250 ms | worker 큐 대기 포함 |
| in-flight requests | ≤ 8 | Queued + Loading (메시·텍스처 각각) |
| 파일 크기 | ≤ 16 MiB | glTF + 외부 버퍼 합 |
| 정점 | ≤ 262,144 | accessor count 합 |
| 인덱스 | ≤ 1,572,864 | index count 합 |
| 노드 | ≤ 256 | scene 그래프 |
| primitive/mesh | ≤ 16 | |
| 외부 참조 | ≤ 8 | buffer + image URI 수 |

## 9. 게이트 A 판정과 2-A3 인계

- 2-A5의 정적 2메시 장면이 §8의 p95·max·업로드 예산을 모두 만족하면 2-B로 진행한다.
- p95가 예산을 넘으면 2-A6에서 업로드 분할·상한·완료 반영 정책을 먼저 수정한다.
- 실패 시 기존 씬 유지와 종료 시 소유자 정리는 2-A7에서 검증한다.
- 2의 코드와 정확히 일치해야 한다.
  특히 `oversized_vertex_count`가 `size_limit_exceeded`가 되도록 검사 순서를 지킨다.
