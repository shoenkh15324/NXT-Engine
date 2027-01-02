# 03-pipeline — 렌더링 파이프라인

이 폴더는 NXT Engine의 **렌더링 파이프라인**을 설명합니다.

초기화부터 프레임 렌더링, 종료까지의 파이프라인 단계를 다룹니다.
렌더 패스처럼 기능별로 깊이 있는 동작은 [`passes/`](passes/) 폴더에 따로 정리합니다.

## 문서 목록

| 문서 | 설명 |
|---|---|
| [initialization.md](initialization.md) | 엔진 초기화 — 창, 디바이스, 렌더러, 패스·descriptor·인스턴스 슬롯, 잡 시스템 조립 |
| [frame.md](frame.md) | 프레임 처리 — 이벤트 → 명령 기록 → 제출 → 표시, present mode와 폴백 |
| [engine-overview.md](engine-overview.md) | 엔진 전체 흐름 — 초기화, 에셋 로딩, 프레임 루프, 종료의 큰 시퀀스 |
| [rendering.md](rendering.md) | 렌더링 전체 흐름 — 컬링, 배칭, 인스턴스 업로드, 그래프 실행, shadow·sky·scene·grid·후처리/copy 연결 |
| [render-graph.md](render-graph.md) | 렌더 그래프 적용 상세 — 자원 import/create, 패스 선언, 검증·위상 정렬, 수명·배리어 계획, transient 풀, 폴백 |
| [batching-instancing.md](batching-instancing.md) | 배칭과 인스턴싱 — `BatchKey`, 두 번 훑기, `InstanceUploader` 슬롯, 배치당 draw 하나, 폴백 |
| [async-asset-loading.md](async-asset-loading.md) | 비동기 에셋 로딩·업로드 — 로딩 worker, 완료 이벤트, 프레임 예산 업로드, World 게시, 씬 세대·취소·종료 |
| [data-parameters.md](data-parameters.md) | 과학 데이터 상태·파라미터 계약 — DatasetService, DataParameter descriptor·provider, 프로젝트 참조, 7-A7/7-D/8-C 확장점 |
| [camera-and-input.md](camera-and-input.md) | 카메라와 입력 — 플랫폼 키·마우스, 환경 단축키, 캡처, 피킹, Free Fly 컨트롤러, 프레임 반영 |
| [performance.md](performance.md) | 프레임 성능 표본 — Profiler, FrameStats, p50/p95, Phase 4·5 그래프·그림자·인스턴스·간접·IBL·후처리 지표 |
| [lifecycle.md](lifecycle.md) | 리사이즈와 종료 — recreate, Phase 4·5 자원 해제 순서, Scheduler stop/join |
| [job-runtime.md](job-runtime.md) | 잡 런타임 상세 — Scheduler→WorkerPool→Worker→Job/JobCounter, ThreadSource, 컬링 worker와 메인 스레드 역할 |
| [scene-lifecycle.md](scene-lifecycle.md) | 씬 수명 — 오브젝트 추가·게시·전환·언로드와 세대, 씬 소유 GPU 지연 파괴 |

## 패스 상세 문서

| 문서 | 설명 |
|---|---|
| [passes/scene-pass.md](passes/scene-pass.md) | ScenePass — set 0~3·5(다중 간접 set 4 포함), push constant, 파이프라인 캐시, SPIR-V 계약 검증, GPU cull·다중 간접·간접·다중 드로우·인스턴스·일반 경로, IBL·조명·그림자 셰이더 계산 |
| [passes/shadow-pass.md](passes/shadow-pass.md) | ShadowPass — 캐스터 AABB와 방향광 직교 행렬·텍셀 스냅, 그림자 맵 view 두 개, bias·normal offset·3×3 PCF, DepthWrite→Sampled 배리어 |
| [passes/environment-pass.md](passes/environment-pass.md) | EnvironmentPass — procedural sky와 pre-filtered cubemap 스카이박스의 역투영 방향, grid의 `Y=+0.02` 교점·깊이 테스트·LOD·페이드, 프리셋과 환경 키 |
| [passes/copy-pass.md](passes/copy-pass.md) | 멀티패스와 CopyPass — offscreen 조건, dzn BGRA 회피 형식, R/B 채널 스왑, `TransferSrc`/`TransferDst`/`Present` 배리어, transient 재사용 |
| [passes/compute-pass.md](passes/compute-pass.md) | ComputePass — 후처리 gain 이미지 compute 생성 (5-C3) |
| [passes/post-process-pass.md](passes/post-process-pass.md) | PostProcessPass — HDR bloom 추출·blur·ACES tonemap (5-D4) |
| [passes/ibl-pass.md](passes/ibl-pass.md) | IBL 생성 패스 — irradiance·prefilter·BRDF LUT GPU 생성 (5-D3) |
| [passes/ui-pass.md](passes/ui-pass.md) | UiPass — 중립 UiDrawData 소비, 알파 블렌딩·scissor·폰트 아틀라스 (7-A0) |
| [passes/volumetric-pass.md](passes/volumetric-pass.md) | VolumetricRayMarchPass — 3D 볼륨 레이 마칭, VolumeTexture, TF LUT, 데이터셋 업로드 연결 (6-B/6-C) |

## 추천 읽기 순서

1. [rendering.md](rendering.md)로 한 프레임의 전체 흐름을 잡습니다.
2. [render-graph.md](render-graph.md)로 패스가 어떤 틀 위에서 실행되는지 이해합니다.
3. 관심 있는 패스 문서를 [`passes/`](passes/)에서 읽습니다.
4. [batching-instancing.md](batching-instancing.md), [async-asset-loading.md](async-asset-loading.md), [camera-and-input.md](camera-and-input.md)로 주변 흐름을 이어 붙입니다.

바인드리스/간접 드로우/GPU 컬링 전체 아키텍처는 [../02-components/bindless-indirect.md](../02-components/bindless-indirect.md)에 정리되어 있습니다.
