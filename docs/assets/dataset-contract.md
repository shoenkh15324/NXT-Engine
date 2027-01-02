# 데이터셋 입력·상태·파라미터 계약 (6-C1·6-C2·6-C5)

> [phase6.md](../roadmap/phase6.md) 6-C1·6-C2·6-C5의 산출물이다.
> 계약을 바꿔야 하면 이 문서, fixture, `dataset_contract.hpp`, fixture manifest를 같은 커밋에서 갱신한다.
> - 계약 코드: `src/nxt/assets/dataset/dataset_contract.hpp` - 파서: `src/nxt/assets/dataset/dataset_parser.hpp`/`.cpp`
> - 상태 기계: `src/nxt/assets/dataset/dataset_service.hpp`/`.cpp` - 볼륨 매핑: `src/nxt/assets/dataset/dataset_volume_mapping.hpp`/`.cpp`
> - 중립 파라미터: `src/nxt/assets/dataset/data_parameter.hpp`/`.cpp` - 참조 스키마: `src/nxt/assets/dataset/dataset_reference.hpp`/`.cpp`
> - CPU 결과: `src/nxt/assets/types/cpu_dataset.hpp` - fixture: `tests/fixtures/dataset/`, `tests/nxt/assets/dataset/dataset_fixture_manifest.hpp`
> - fixture 안내: `tests/fixtures/dataset/README.md` - 계약 검증: `tests/nxt/assets/dataset/dataset_contract_test.cpp`
> - 상태·매핑 검증: `tests/nxt/assets/dataset/dataset_service_test.cpp`, `tests/nxt/assets/dataset/dataset_volume_mapping_test.cpp`
> - 파라미터·참조 검증: `tests/nxt/assets/dataset/data_parameter_test.cpp`, `tests/nxt/assets/dataset/dataset_reference_test.cpp`
> - 설계 문서: [data-parameters.md](../design/03-pipeline/data-parameters.md)

## 1. 범위

6-C1은 **텍스트 헤더 + 스칼라 3D 배열** 하나를 읽어 CPU 샘플과 메타데이터로 바꾸는 경계를 검증한다.
6-C2는 그 CPU 데이터를 프레임 예산 안에서 GPU 볼륨 텍스처로 올려 볼류메트릭 패스에 연결하고,
요청·교체·취소·진행률·오류 상태를 중립 계약으로 제공한다(§7).
6-C5는 6-D·Phase 8 UI가 공유할 중립 파라미터·provider·프로젝트 참조 계약을 고정한다(§11~§13).

- 형식: `.raw`(raw3), `.csv`
- 스칼라 타입: `uint8`, `uint16`, `int16`, `float32`
- 축 순서: `xyz`(X가 가장 빠름)
- 좌표계: 오른손·Y 위(`right-handed-y-up`)
- 채널: 1(스칼라 볼륨)만 지원한다.
- 도메인 포맷(FITS·HDF5·DICOM)과 멀티 해상도는 Phase 8 범위다.

지원 밖 입력은 **요청 전체를 실패**시킨다. 일부 샘플만 조용히 버리지 않는다.

## 2. 파일 형식 (v1)

파일은 ASCII 헤더와 그 뒤의 페이로드로 이뤄진다.

```text
nxt-dataset 1
format=raw3
dims=4,3,2
scalar=float32
spacing=0.5,0.5,1.0
unit=m
axes=xyz
transfer=blue-red

<페이로드>
```

### 2.1 헤더

| 요소 | 규칙 |
|---|---|
| 매직 줄 | `nxt-dataset <버전>`. 버전은 `1`만 지원한다. |
| 지시자 | `key=value` 한 줄에 하나. 빈 줄이 헤더 종료다. |
| 필수 지시자 | `format`, `dims`, `scalar` |
| 선택 지시자 | `spacing`, `unit`, `axes`, `transfer` |
| `format` | `raw3` 또는 `csv`. 확장자에서 고른 형식과 같아야 한다. |
| `dims` | `W,H,D` 세 양의 정수. 0이거나 최대 차원을 넘으면 실패한다. |
| `scalar` | `uint8`, `uint16`, `int16`, `float32` |
| `spacing` | 세 양의 유한수 `sx,sy,sz`. 없으면 `1,1,1` |
| `unit` | 공백 없는 출력 가능 ASCII, 최대 64자. 없으면 빈 문자열 |
| `axes` | `xyz`만 지원한다. |
| `transfer` | `[a-z0-9-]` 이름, 최대 32자. 없으면 `blue-red` |
| 중복·미지원 키 | `malformed_header` |
| 헤더 영역 | 최대 1024바이트, 매직 줄 포함 최대 16줄 |

`format`·`dims`·`scalar`가 없으면 `missing_required_field`, 지원하지 않는 `scalar`는
`unsupported_scalar_type`이다.

### 2.2 페이로드

- **raw3**: 헤더 뒤에 고정 폭 스칼라 배열이 리틀엔디언으로 이어진다.
  길이는 `W*H*D*scalarByteSize` 바이트와 정확히 같아야 한다.
- **csv**: `H*D`개 행, 각 행에 `W`개 값을 쉼표로 구분한다.
  샘플 인덱스는 `row * W + col`이다.
- float32 샘플은 유한해야 한다. NaN·Inf는 `non_finite_value`다.
- 정수 CSV 값은 스칼라 타입 범위 안이어야 한다.

### 2.3 샘플 순서

`samples`는 X가 가장 빠르고 그다음 Y, 마지막이 Z인 x-fastest 순서다.
인덱스는 `x + dims[0] * (y + dims[1] * z)`이다.
디코딩 결과는 항상 `float32`이며, 원본 타입은 `metadata.scalarType`에 남는다.

## 3. 메타데이터 (`DatasetMetadata`)

| 필드 | 의미 |
|---|---|
| `sourcePath` | 원본 파일 경로 |
| `format` | `raw3` 또는 `csv` |
| `dims` | 3축 복셀 수 `(x, y, z)` |
| `scalarType` | 원본 스칼라 타입 |
| `channels` | 채널 수(6-C1은 1) |
| `valueMin`, `valueMax` | 유효 범위. 모든 샘플이 유한하므로 최소·최대가 범위다. |
| `voxelSpacing` | 축별 복셀 간격 |
| `unit` | 물리 단위(없으면 빈 문자열) |
| `axisOrder` | 값 나열 순서(`xyz`) |
| `coordinateSystem` | 좌표계(`right-handed-y-up`) |
| `recommendedTransfer` | 권장 전송 함수 이름(기본 `blue-red`) |
| `formatVersion` | 헤더 버전(1) |
| `fileBytes` | 파일 전체 바이트 수(헤더 포함) |
| `contentHash` | 파일 전체 바이트의 FNV-1a 64 해시 |

같은 입력 바이트는 항상 같은 메타데이터와 샘플을 만든다.
렌더러·GPU 타입을 참조하지 않는다.

## 4. 입력 상한 (`DatasetLimits`)

| 항목 | 기본값 |
|---|---|
| 최대 파일 바이트 | 64 MiB |
| 축 최대 복셀 수 | 1024 |
| 최대 복셀 수 | 16,777,216 |
| 디코딩 후 최대 바이트 | 64 MiB |
| 최대 헤더 바이트 | 1024 |
| 최대 헤더 줄 수 | 16 |

상한 초과는 요청 전체를 실패시킨다. 기본값은 6-C4 측정 전 기준선이며,
측정 결과에 따라 이 계약과 코드를 같은 커밋에서 갱신한다.

## 5. 오류와 복구

모든 파싱 오류는 `DatasetError{code, stage}`로 보고한다.

| 코드 | 범주 | 대표 원인 |
|---|---|---|
| `file_not_found` | io | 파일 없음 |
| `file_unreadable` | io | 권한·IO 오류, 일반 파일 아님 |
| `file_too_large` | budget | 파일 크기 상한 초과 |
| `unsupported_format` | format | 확장자·헤더 버전·헤더 format 불일치 |
| `malformed_header` | format | 매직 줄·헤더 구문·중복/미지원 키·헤더 상한 |
| `missing_required_field` | schema | `format`·`dims`·`scalar` 누락 |
| `unsupported_scalar_type` | unsupported | 지원하지 않는 `scalar` |
| `invalid_dimensions` | data | 0 차원·최대 차원 초과 |
| `dimension_mismatch` | data | raw 길이, CSV 행·열 수 불일치 |
| `malformed_value` | data | CSV 값 구문·정수 범위 오류 |
| `non_finite_value` | data | NaN·Inf 샘플 |
| `invalid_spacing` | data | 복셀 간격이 세 양의 유한수가 아님 |
| `invalid_metadata` | data | `unit`·`axes`·`transfer` 값 규칙 위반 |
| `memory_limit_exceeded` | budget | 복셀 수·디코딩 바이트 상한 초과 |
| `upload_failed` | upload | GPU 볼륨 업로드 시작·매핑·검증 실패 (6-C2) |
| `cancelled` | cancelled | 취소·교체·stale 완료로 폐기 (6-C2) |

- 부분 성공은 없다. 첫 오류 하나만 보고하고 `detail`에 상세 문자열을 남긴다.
- `stage`는 파싱 오류가 `parse`, 업로드 오류가 `upload`다. 6-C1 파싱 단계 계약은 그대로다.
- 모든 데이터셋 오류는 복구 가능(`recoverable() == true`)이다.
  다른 데이터셋을 요청하거나 파일을 고쳐 다시 요청하면 계속 진행할 수 있다.
- 파싱 실패한 요청은 `Failed` 상태와 오류 코드를 남기며 샘플 바이트를 0으로 유지한다.

## 6. 비동기 로딩 경로

6-C1은 2-A/2-B와 같은 worker·완료 이벤트·`AssetLoader::pump()` 구조를 쓴다.

1. `Engine::requestDataset(path)` → `AssetLoader::requestDataset` →
   `AsyncAssetLoader::requestDataset`이 `AssetManager`에 `CpuDataset` 요청을 등록한다.
2. 로딩 전용 worker가 `loadDatasetFile(path)`로 파일 읽기·파싱·디코딩을 수행한다.
3. worker는 완료 핸들·오류 코드만 이벤트 큐에 게시한다.
4. 메인 스레드의 `AssetLoader::pump()`가 이벤트를 소비해 `CpuReady`/`Failed`를 반영한다.

요청은 씬 세대 0(App 소유)이라 씬 전환과 무관하게 완료된다.
언로드 뒤 도착한 완료는 stale로 폐기하고 오류로 세지 않는다.
메인 스레드는 파일 크기에 비례해 기다리지 않는다.
파일 경로는 `contentRoot` 기준이 아니라 호출자가 준 파일시스템 경로를 그대로 쓴다.

6-C2부터 파싱 완료(`CpuReady`)는 곧바로 `Uploading`으로 이어지고, GPU 업로드가 끝나
`Ready`가 되어야 활성 볼륨이 교체된다. CPU 샘플은 업로드가 끝나면 즉시 해제된다.

## 7. 데이터셋 상태·업로드 계약 (6-C2)

### 7.1 상태·식별자

- `DatasetId`는 요청마다 1부터 증가하는 안정적 식별자이고 `DatasetGeneration`은 교체마다 1 증가한다.
- `DatasetState`: `Idle → Queued → Loading(parse) → Uploading → Ready`, 또는 `Failed`/`Cancelled`.
- `DatasetStatus`는 상태·단계·진행률 가능 여부·진행률(0..1)·읽은/전체 파일 바이트·
  올린/전체 업로드 바이트·메타데이터·`DatasetError`를 담는다.
- `DatasetService`(`src/nxt/assets/dataset/dataset_service.hpp`)는 메인 스레드에서
  `beginRequest/markLoading/markReadProgress/markUploading/markUploadProgress/markReady/markFailed/markCancelled`
  와 읽기 전용 `status/latestStatus/activeStatus`를 제공한다. 렌더러·UI 타입을 참조하지 않는다.
 6-C5 의미 API `request`·`replace`·`cancel`·`snapshot`·`activeSnapshot`은 같은 상태 기계를 그대로
  노출한다(`request/replace`는 진행 중 요청만 취소하고 활성 `Ready` 데이터셋을 유지한다).
- 진행률은 분모를 알 때만(`progressKnown == true`) 유효하다. 파싱 전에는 모름이고,
  업로드 중에는 `uploadedBytes / totalUploadBytes`, `Ready`면 1이다.

### 7.2 교체·취소·실패 의미

- 새 요청이 들어오면 진행 중(Queued/Loading/Uploading)인 이전 요청은 `Cancelled`로 끝내고
  새 `DatasetId`를 발급한다. 이미 `Ready`인 활성 데이터셋은 유지한다.
- 새 데이터셋이 `Ready`가 되는 순간에만 활성 볼륨을 원자적으로 교체한다.
  업로드 중·취소·실패 동안에는 이전 활성 볼륨을 계속 렌더한다.
- 첫 `Ready` 전에는 볼륨 텍스처 생성 시의 초기 절차적 볼륨이 대체 값으로 보인다.
- 취소·교체로 폐기된 요청은 스테이징·미완성 GPU 자원과 CPU 요청을 즉시 해제하고,
  늦게 도착한 완료(stale)는 상태를 바꾸지 않으며 오류로 세지 않는다.
- 업로드 시작·매핑·검증 실패는 `Failed` 상태와 `upload_failed`(`stage=upload`) 오류로 남는다.
  검증 불일치 시 새 이미지만 버리고 이전 활성 볼륨을 유지한다.

### 7.3 스칼라 → 볼륨 매핑

- `dataset_volume_mapping.hpp`가 중립 CPU 매핑을 담당한다.
- 스칼라 값은 `metadata.valueMin/valueMax` 기준으로 `[0,1]`에 선형 정규화하고 범위 밖은 클램프한다.
  `valueSpan() == 0`인 상수 데이터는 `0.5`를 쓴다.
- 대상 해상도는 렌더러 볼륨 텍스처의 정육면체 한 변(기본 32, `kMinVolumeTextureSize..kMaxVolumeTextureSize`)이다.
  비정육면체 데이터셋도 복셀 중심 최근접 매핑 `s = (target * sourceDim) / targetSize`로 리샘플한다.
- 텍셀 RGBA는 `R = 정규화 밀도`, `GBA = 같은 밀도의 회색`이다.
  따라서 R을 LUT로 색인하는 모든 TF 프리셋(texel·blue-red·blackbody·grayscale)이 데이터와 TF 변경에 반응한다.

### 7.4 프레임 예산 업로드와 검증

- `AssetLoader::requestDataset()`이 `DatasetId`를 반환하고 `AssetLoader::pump()`의
  `pumpDatasets()`가 업로드 바이트 예산(`uploadBytesPerFrame`) 안에서 매핑·스테이징 복사를 슬라이스로 수행한다.
  업로드 중에도 프레임이 진행되고, 예산이 모자라면 `uploadDeferred`로 다음 프레임에 미룬다.
- `Renderer::beginVolumeUpload/appendVolumeUpload/cancelVolumeUpload`가 볼륨 텍스처 스테이징을 제어한다.
  마지막 슬라이스에서 새 3D 이미지를 복사·샘플링 검증(`validationMismatches() == 0`)한 뒤
  `device.waitIdle()` 뒤에 이전 이미지·뷰를 해제하고 레이 마칭 descriptor를 새 view로 다시 묶는다.
- 업로드 완료 시 CPU 데이터셋은 `AssetManager`에서 해제되고 `datasetUploads`·`datasetUploadBytes`가 누적된다.

## 8. CLI와 리포트

- `--data on|off` (기본 off)과 `--data-path PATH`는 함께 써야 한다.
- `--data on`은 `--data-path`가 없으면 거부되고, `--data-path`만 주면 `--data off`여도 거부된다.
- `--stress`는 `--data on --data-path PATH`와 함께 써서 frame-lifetime 로딩·300프레임 수명 검증을 포함할 수 있다.
  `--feature-report`와는 함께 쓸 수 없다.
- `--data-param KEY=VALUE`(반복 가능, 6-C5)는 중립 파라미터 직렬화 키를 같은 descriptor 검증 경로로 적용한다.
  `--ray-march-steps`·`--volume-size`·`--tf`도 같은 `DataParameterState` 경로를 쓴다.
- 실행 종료까지 데이터셋이 `Ready`가 아니면 실패로 처리한다(`Failed`·`Cancelled`·미완료).
- 벤치마크 로그·JSON의 자산 총계에 `datasetCompleted`·`datasetFailed`·`datasetUploads`·`datasetUploadBytes`·`datasetDeferred`가 추가된다.
- 벤치마크 로그 `benchmark: dataset`은 `state/error/stage/progressKnown/progress/readBytes/uploadBytes/totalBytes/totalUploadBytes`와
  `id/generation/errorCategory/messageKey/recoverable`을 남긴다. JSON `dataset` 객체도 같은 필드와 메타데이터 전체
  (format·dims·scalarType·channels·valueMin/Max·spacing·unit·axes·coordinateSystem·transfer·formatVersion·fileBytes·hash·
  voxelCount)를 담는다. 요청·업로드 시작·완료·취소·실패는 `Assets.Loaders` 로그에도 같은 코드와 필드로 남는다.
- JSON `settings`에 `data`, `dataPath`가, top-level `dataParameters`에 중립 파라미터 키·값이 기록되고
  `benchmark: data parameters` 로그도 같은 키·값을 남긴다.
- `datasetFailed`가 1 이상이면 리포트 상태가 `asset-failed`가 된다.

## 9. Fixture

파일 바이트 전체에 FNV-1a 64(offset basis `0xcbf29ce484222325`, prime `0x100000001b3`)를
적용한다. 테스트가 manifest와 이 표의 경로·해시·오류를 대조한다.

| 파일 (`tests/` 기준) | 바이트 | FNV-1a 64 | 기대 오류 | 용도 |
|---|---:|---|---|---|
| `fixtures/dataset/scalar_4x3x2.csv` | 168 | `0xc2481a7a447c86b4` | 없음 | CSV 정상, float32, x-fastest, spacing·unit·transfer |
| `fixtures/dataset/scalar_3x2x2_uint16.raw` | 76 | `0x0c7a9c373860b6f7` | 없음 | raw3 정상, uint16 리틀엔디언 |
| `fixtures/dataset/scalar_2x2x2_float32.raw` | 99 | `0xc0cca2570eea16f6` | 없음 | raw3 정상, float32, 음수·범위 |
| `fixtures/dataset/scalar_2x2x2_int16.raw` | 74 | `0x3c7bdb0b8c4fd2e1` | 없음 | raw3 정상, int16, unit |
| `fixtures/dataset/scalar_2x2x2_uint8.raw` | 59 | `0xeaff38a333420ca1` | 없음 | raw3 정상, uint8 |
| `fixtures/dataset/corrupt_header.raw` | 52 | `0xf88a36bf100fbdc5` | `malformed_header` | 매직 줄 오류 |
| `fixtures/dataset/unsupported_format.obj` | 8 | `0x9b4a0d0e43a4f4e1` | `unsupported_format` | 지원하지 않는 확장자 |
| `fixtures/dataset/unsupported_version.raw` | 52 | `0x1362bcadaf8edb86` | `unsupported_format` | 지원하지 않는 헤더 버전 |
| `fixtures/dataset/unsupported_scalar.raw` | 54 | `0xa4abd9ad622a75e2` | `unsupported_scalar_type` | float64 스칼라 |
| `fixtures/dataset/missing_field.raw` | 39 | `0x84d48366631fc6f0` | `missing_required_field` | scalar 지시자 누락 |
| `fixtures/dataset/invalid_dimensions.raw` | 51 | `0x5a210127f3e8322b` | `invalid_dimensions` | 0 차원 |
| `fixtures/dataset/dimension_mismatch.raw` | 55 | `0x8c89523717926f69` | `dimension_mismatch` | raw 페이로드 길이 불일치 |
| `fixtures/dataset/malformed_value.csv` | 59 | `0xdffeced65fa92cd6` | `malformed_value` | CSV 값 구문 오류 |
| `fixtures/dataset/csv_row_mismatch.csv` | 60 | `0x1c375f188c2e3cfb` | `dimension_mismatch` | CSV 행 수 불일치 |
| `fixtures/dataset/non_finite.raw` | 61 | `0x6fd9619349ae7b96` | `non_finite_value` | float32 NaN 샘플 |
| `fixtures/dataset/invalid_spacing.raw` | 66 | `0x39e3dfbe63745cfb` | `invalid_spacing` | 0 복셀 간격 |
| `fixtures/dataset/invalid_metadata.raw` | 61 | `0x4bef82afd6ce06fa` | `invalid_metadata` | 지원하지 않는 axes |
| `fixtures/dataset/missing_dataset.raw` | - | - | `file_not_found` | 의도적으로 없는 파일 |

## 10. 수정 규칙

fixture를 바꾸면 manifest와 이 문서의 해시를 같은 커밋에서 갱신한다.
헤더 지시자·상한·오류 코드를 바꾸면 `dataset_contract.hpp`, 파서, 테스트, 이 문서를
함께 갱신한다.

## 11. 데이터·시각화 파라미터 계약 (6-C5)

중립 계약은 `src/nxt/assets/dataset/data_parameter.hpp`/`.cpp`에 있다. 데이터 계층은
Editor/UI 라이브러리·위젯 타입을 포함하지 않는다. `DataParameterDescriptor`는 값 타입,
범위, 옵션, 기본값, 적용 분류, 단위, 직렬화 키(`key`), 표시/메시 키(`labelKey`), 설명을
제공하고 `DataParameterState`는 같은 descriptor로 검증·직렬화·파싱한다.

| 직렬화 키 | 타입 | 기본값 | 범위·옵션 | 적용 분류 | 검증 규칙 |
|---|---|---|---|---|---|
| `nxt.data.normalization.min` | float | `0` | 유한수 | Live | `max > min` |
| `nxt.data.normalization.max` | float | `1` | 유한수 | Live | `max > min` |
| `nxt.data.normalization.clamp` | bool | `on` | `on/off` | Live | 불리언 |
| `nxt.data.normalization.gamma` | float | `1` | `0.1..8.0` | Live | 유한·범위 |
| `nxt.tf.preset` | enum | `blue-red` | `texel`·`blue-red`·`blackbody`·`grayscale`·`bone`·`soft-tissue`·`air` | Live | 옵션 이름 |
| `nxt.tf.colormap` | enum | `blue-red` | `blue-red`·`blackbody`·`grayscale`·`viridis` | Live | 옵션 이름 |
| `nxt.volume.resolution` | int | `32` | `8..128` voxels | Rebuild | 정수·범위 |
| `nxt.volume.rayMarchSteps` | int | `64` | `8..512` steps | Live | 정수·범위 |
| `nxt.volume.rayMarchMaxDistance` | float | `1.0` | `0.01..1.0` fraction | Live | 유한·범위 |
| `nxt.volume.densityScale` | float | `1.0` | `0..8` | Live | 유한·범위 |
| `nxt.volume.absorption` | float | `1.0` | `0..8` | Live | 유한·범위 |
| `nxt.volume.scattering` | float | `1.0` | `0..8` | Live | 유한·범위 |
| `nxt.volume.clipping.enabled` | bool | `off` | `on/off` | Live | 불리언 |
| `nxt.volume.clipping.planeNormal` | float3 | `0,0,1` | 유한수 | Live | 영벡터 금지 |
| `nxt.volume.clipping.planeDistance` | float | `0` | `-16..16` | Live | 유한·범위 |
| `nxt.volume.clipping.boxMin` | float3 | `-1,-1,-1` | 각 축 `-16..16` | Live | 각 축 `min <= max` |
| `nxt.volume.clipping.boxMax` | float3 | `1,1,1` | 각 축 `-16..16` | Live | 각 축 `min <= max` |
| `nxt.volume.samplingQuality` | enum | `medium` | `low`·`medium`·`high` | Live | 옵션 이름 |

- 타입 불일치·비유한수·범위 초과·잘못된 enum·영벡터·교차 필드(정규화 `min>=max`,
  클리핑 박스 `min>max`)는 `DataParameterError {code, id, key}`로 거부하고 기존 상태를
  바꾸지 않는다.
- `DataParameterState` 직렬화는 `nxt-data-parameters 1`과 descriptor 순서의 `key=value` 줄이다.
  bool은 `on/off`, float3은 `x,y,z`이며 잘못된 버전·미지 키·누락·중복·파싱 오류를 거부한다.
- `DataParameterProvider`는 `descriptors/read/readByKey/write/writeByKey/state`를 제공한다.
  apply callback이 있으면 검증된 변경만 엔진 apply 경로로 넘기고 callback 오류 시 상태를
  바꾸지 않는다. `Engine::dataParameterProvider()`가 이 adapter를 소유하며,
  `Engine::setDataParameter`/`EngineDesc::dataParameters`가 CLI·헤드리스·향후 GUI의 공통 경로다.
- 6-C5에서 즉시 엔진에 연결되는 Live 항목은 `rayMarchSteps`(다음 프레임 push constant),
  `tf.preset`·`tf.colormap`(기존 예산 LUT 업로드 경로)이다. 나머지 Live 항목과 Rebuild 항목은
  중립 상태·검증·직렬화가 먼저 고정되고, 6-D2/D3/D4가 렌더러·정규화·재생성 경로를 이어 붙인다.
  CLI·EngineDesc 초기화는 모든 descriptor 값을 검증해 시작 설정에 적용한다.

## 12. 프로젝트 데이터셋·프리셋 참조 스키마 (6-C5)

`src/nxt/assets/dataset/dataset_reference.hpp`/`.cpp`가 7-A9 프로젝트 저장이 재사용할 중립 스키마를 제공한다.

- `DatasetMetadataSummary`: `format`, `dims`, `scalarType`, `channels`, `valueMin`, `valueMax`,
  `voxelSpacing`, `unit`, `axisOrder`, `coordinateSystem`, `recommendedTransfer`, `formatVersion`,
  `fileBytes`, `contentHash`.
- `DatasetReference { schemaVersion=1, path, contentHash, summary }`:
  `summarizeDatasetMetadata`·`makeDatasetReference`·`datasetReferenceMatches`로 만들고 검증한다.
  텍스트 직렬화는 `nxt-dataset-ref 1` 헤더와 `path/hash/format/dims/scalar/channels/valueMin/valueMax/
  spacing/unit/axes/coordinateSystem/transfer/formatVersion/fileBytes` 키다(7-A9 JSON도 같은 키를 쓴다).
- `PresetReference { schemaVersion=1, key, source(builtin|user|project), parametersHash }`:
  `makePresetReference`가 `DataParameterState` 직렬화의 FNV-1a 64를 `parametersHash`로 기록한다.
  텍스트 직렬화는 `nxt-preset-ref 1` 헤더와 `key/source/parametersHash` 키다.
- 프리셋 내용은 7-A9 Preset 저장소가 소유하고 프로젝트 참조는 식별자·출처·해시만 저장한다.
  데이터셋 파일이 사라지거나 해시·요약이 다르면 프로젝트 로딩은 누락/불일치 오류를 표시하고
  나머지 씬 상태를 보존한다.

## 13. 6-D·Phase 8 재사용 확장점 (6-C5)

- **7-A7 PropertyRegistry**: `DataParameterProvider::descriptors()`를 순회해 중립 descriptor를
  `PropertyDescriptor`(타입·단위·범위·열거·적용 분류·직렬화 키·설명)로 변환하고, `PropertyChange`는
  `provider.write(id, value)`로 보낸다. UI는 provider/상태만 참조하고 렌더러·GPU 핸들을 모른다.
- **6-D1 Dataset Browser**: `DatasetService`의 `request/replace/cancel/snapshot`과
  `DatasetStatus`의 state/stage/progress/error/metadata를 표시하고, 프로젝트에는 `DatasetReference`를 저장한다.
- **6-D2/D3/D4**: TF/컬러맵·정규화·해상도 재생성·density/absorption/scattering·클리핑·샘플링 품질의
  렌더러 적용을 provider callback 또는 Engine apply 경로에 추가한다. 기존 descriptor 키·타입·기본값·
  적용 분류를 바꾸지 않고 적용 구현만 확장한다.
- **8-C**: FITS·HDF5·DICOM 어댑터는 `DatasetFormat`·`DatasetMetadataSummary`·`DatasetService` 계약을
  확장하고 같은 `DataParameterProvider`·참조 스키마를 재사용한다. 도메인 전용 파라미터는 새 key를
  추가하되 기존 키 의미를 바꾸지 않는다.
