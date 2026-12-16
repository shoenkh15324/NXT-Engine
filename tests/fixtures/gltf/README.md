# 2-A glTF fixture

2-A 입력 계약을 검증하는 정적 테스트 데이터다. 엔진 콘텐츠(`content/`)와 격리된
테스트 전용 폴더이며, 빌드나 테스트가 이 파일들을 생성하지 않는다. 저장소에 커밋된
바이트가 기준이다.

- 계약: `docs/assets/gltf-input-contract.md`
- 목록·해시: `tests/nxt/assets/gltf_fixture_manifest.hpp`
- 검증: `tests/nxt/assets/gltf/gltf_contract_test.cpp`

## 파일

| 파일 | 용도 |
|---|---|
| `triangle_indexed.gltf` + `.bin` | 외부 버퍼, 인덱스, TRS, UV. 다른 fixture의 기준 |
| `triangle_normal.gltf` + `.bin` | `NORMAL` accessor 경로, 정점별 노멀 방향 기준값 (4-B1) |
| `triangle_embedded.gltf` | base64 data URI, 비인덱스 경로 |
| `triangle.glb` | GLB 컨테이너, BIN chunk |
| `corrupt_json.gltf` | JSON 문법 오류 |
| `corrupt_container.glb` | GLB magic·길이 오류 |
| `corrupt_accessor_range.gltf` | accessor가 bufferView 범위를 넘음 |
| `unsupported_mode.gltf` | `TRIANGLE_STRIP` |
| `unsupported_extension.gltf` | `extensionsRequired` |
| `unsupported_attribute.gltf` | `JOINTS_0` |
| `unsupported_index_type.gltf` | uint8 인덱스 |
| `unsupported_format.obj` | `.obj` 입력 |
| `missing_external_buffer.gltf` | 외부 `.bin` 누락 |
| `oversized_vertex_count.gltf` | 선언 정점 수가 예산 초과 |
| `unsupported_texture_reference.gltf` | `normalTexture` 참조 (2-B1) |
| `textured_missing_image.gltf` | `baseColorTexture` 참조, 이미지 누락은 텍스처 요청에서 보고 (2-B1) |

`missing_input.gltf`는 의도적으로 없다. 경로 누락 테스트에 쓴다.

## 해시

파일 바이트 전체에 FNV-1a 64를 적용한다.

- offset basis: `0xcbf29ce484222325`
- prime: `0x100000001b3`

테스트가 manifest와 대조한다.

## 수정

fixture를 바꾸면 manifest와 계약 문서의 해시를 같은 커밋에서 갱신한다. 다시 만들 때
특정 도구를 요구하지 않는다. 모든 파일은 glTF 2.0 형식을 따르며
`triangle_indexed.gltf`가 나머지 파일의 기준이다.
