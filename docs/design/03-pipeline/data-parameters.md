# 과학 데이터 상태·파라미터 계약

> [phase6.md](../../roadmap/phase6.md) 6-C5의 설계 문서이다.
> 중립 값·직렬화 키·범위의 단일 표는
> [dataset-contract.md](../../assets/dataset-contract.md) §11~§13에 있다.

## 1. 역할과 경계

6-C5는 6-D·Phase 8 UI가 데이터셋과 시각화 설정을 같은 의미로 다루도록
**UI를 모르는 중립 계층**을 고정한다.

```text
CLI --data / --data-path / --data-param / --tf / --volume-size / --ray-march-steps
        │
        ▼
assets::dataset::DatasetService            요청·교체·취소·상태 스냅숏
assets::dataset::DataParameterState        값·범위·기본값·직렬화·교차 검증
assets::dataset::DataParameterProvider     descriptor 읽기 + 검증된 write
        │
        ├─ Engine::dataParameterProvider() — apply callback을 엔진 경로에 연결
        ├─ 7-A7 PropertyRegistry adapter    — descriptor를 Property로 변환(후속)
        └─ apps/sandbox report/log          — JSON과 로그에 같은 키·값 기록
```

- `src/nxt/assets/dataset/*`는 `nxt_assets`에 속하며 `nxt_renderer`·`nxt_engine`·Editor/UI
  헤더를 include하지 않는다. 렌더러 타입을 모르는 문자열 참조(프리셋 이름, 컬러맵 이름)만
  쓴다.
- `Engine`은 provider를 소유하고 callback을 통해 기존 적용 경로(`setTransferFunctionPreset`,
  `Renderer::setVolumeRayMarchSteps` 등)로 연결한다.
- CLI·헤드리스·향후 GUI는 모두 `DataParameterState`/`DataParameterProvider`를 거친다.
  GUI는 7-A7 `PropertyDescriptor`/`PropertyChange`를 통해 같은 provider를 호출한다.

## 2. 상태·오류·진행률

- `DatasetService`는 `request/replace/cancel/snapshot/activeSnapshot` 의미 API와
  `beginRequest/mark*` 전이 API를 함께 제공한다. `DatasetStatus`는 `DatasetState`,
  `DatasetStage`, 진행률(`progressKnown/progress`), 읽기·업로드 바이트, `DatasetError`를
  담는다.
- 교체 중에는 이전 `Ready` 데이터셋을 유지하고 새 요청이 `Ready`일 때만 활성 식별자를
  바꾼다. 취소·stale 완료는 자원을 남기지 않는다.
- 오류 코드·범주·메시 키·복구 가능 여부는 로그(`dataset metadata`/`dataset failed`/
  `dataset still loading at exit`), 벤치마크 로그(`benchmark: dataset`), JSON `dataset`
  객체가 같은 `toString`/`categoryOf`/`DatasetError` 값을 쓴다.

## 3. 파라미터 적용 분류

| 분류 | 6-C5 의미 | 현재 연결 |
|---|---|---|
| Live | 다음 프레임 상태·유니폼·예산 업로드 | `rayMarchSteps`는 다음 프레임 push constant, `tf.preset`·`tf.colormap`은 기존 예산 LUT 업로드 경로. 나머지 Live 항목은 provider 상태·검증·직렬화를 먼저 고정하고 6-D2/D3/D4가 셰이더·매핑을 연결한다 |
| Rebuild | 다음 프레임 경계에서 리소스 재생성·비동기 교체 | CLI 시작 설정은 Renderer/VolumeTexture 생성에 적용하고, 런타임 재생성은 6-D3가 구현한다 |
| SimRestart | 시뮬레이션 재시작 | 7-B 시뮬레이션 계약과 함께 후속 |
| ProcessRestart | 프로세스 재시작 | 시작 설정·읽기 전용 표시 |

- 잘못된 값은 `DataParameterError{code, id, key}`로 거부하며 provider 상태를 바꾸지 않는다.
- `DataParameterState`는 정규화 범위 `min < max`, 클리핑 박스 `min <= max`, 비유한수,
  enum 옵션, 범위, 클리핑 법선 영벡터를 검사한다.
- 같은 상태는 항상 같은 `nxt-data-parameters 1` 직렬화와 `parametersHash`를 만든다.

## 4. 프로젝트 저장 참조

- `DatasetReference`는 경로·내용 해시·메타데이터 요약만 저장한다. 대용량 샘플은 저장하지
  않는다.
- `PresetReference`는 프리셋 key·출처(`builtin|user|project`)·파라미터 상태 해시만 저장한다.
  프리셋 내용은 7-A9 Preset 저장소가 소유한다.
- 프로젝트 로딩 시 해시·요약 비교는 `datasetReferenceMatches`로 하고, 불일치는 명시적
  오류로 처리해 나머지 씬 상태를 파괴하지 않는다.

## 5. 확장점

- **7-A7**: `DataParameterProvider::descriptors()`를 Property provider로 감싼다. 적용 분류·
  직렬화 키·범위·기본값은 중립 descriptor에서 그대로 옮긴다.
- **6-D1**: Dataset Browser가 `DatasetService` 상태 스냅숏과 `DatasetReference`를 사용한다.
- **6-D2/D3/D4**: provider callback 또는 Engine apply 경로에 렌더러 적용을 추가한다.
  기존 키·타입·기본값·분류는 유지한다.
- **8-C**: 새 데이터 포맷은 `DatasetFormat`·`DatasetMetadataSummary`를 확장하고 기존
  참조·파라미터 계약을 재사용한다. 도메인 전용 파라미터는 새 `nxt.*` 키로 추가한다.
