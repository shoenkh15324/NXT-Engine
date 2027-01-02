# 6-C1 데이터셋 fixture

6-C1 데이터 포맷 파서·메타데이터 계약을 검증하는 정적 테스트 데이터다. 엔진
콘텐츠(`content/`)와 격리된 테스트 전용 폴더이며, 빌드나 테스트가 이 파일들을
생성하지 않는다. 저장소에 커밋된 바이트가 기준이다.

- 계약: `docs/assets/dataset-contract.md`
- 목록·해시: `tests/nxt/assets/dataset/dataset_fixture_manifest.hpp`
- 검증: `tests/nxt/assets/dataset/dataset_contract_test.cpp`,
  `tests/nxt/assets/dataset/dataset_parser_test.cpp`

## 파일

| 파일 | 용도 |
|---|---|
| `scalar_4x3x2.csv` | CSV 정상, float32, x-fastest, spacing·unit·transfer |
| `scalar_3x2x2_uint16.raw` | raw3 정상, uint16 리틀엔디언 |
| `scalar_2x2x2_float32.raw` | raw3 정상, float32, 음수·범위 |
| `scalar_2x2x2_int16.raw` | raw3 정상, int16, unit |
| `scalar_2x2x2_uint8.raw` | raw3 정상, uint8 |
| `corrupt_header.raw` | 매직 줄 오류 |
| `unsupported_format.obj` | 지원하지 않는 확장자 |
| `unsupported_version.raw` | 지원하지 않는 헤더 버전 |
| `unsupported_scalar.raw` | float64 스칼라 |
| `missing_field.raw` | scalar 지시자 누락 |
| `invalid_dimensions.raw` | 0 차원 |
| `dimension_mismatch.raw` | raw 페이로드 길이 불일치 |
| `malformed_value.csv` | CSV 값 구문 오류 |
| `csv_row_mismatch.csv` | CSV 행 수 불일치 |
| `non_finite.raw` | float32 NaN 샘플 |
| `invalid_spacing.raw` | 0 복셀 간격 |
| `invalid_metadata.raw` | 지원하지 않는 axes |

`missing_dataset.raw`는 의도적으로 없다. 경로 누락 테스트에 쓴다.

## 형식

모든 파일은 ASCII 헤더로 시작한다. 첫 줄은 `nxt-dataset 1`이고, 다음 줄부터
`key=value` 지시자를 빈 줄까지 나열한 뒤 페이로드가 이어진다.

- `.raw`(raw3): 리틀엔디언 고정 폭 스칼라 배열, x-fastest
- `.csv`: `height * depth`개 행, 각 행 `width`개 값, x-fastest
- 필수 지시자: `format`, `dims`, `scalar`
- 선택 지시자: `spacing`, `unit`, `axes`, `transfer`

## 해시

파일 바이트 전체에 FNV-1a 64를 적용한다.

- offset basis: `0xcbf29ce484222325`
- prime: `0x100000001b3`

테스트가 manifest와 대조한다.

## 수정

fixture를 바꾸면 manifest와 계약 문서의 해시를 같은 커밋에서 갱신한다.
