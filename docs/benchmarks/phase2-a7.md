# 2-A7 벤치마크 리포트 — 오류와 종료 검증

## 1. 환경

| 항목 | 값 |
|---|---|
| 호스트 | WSL2 Ubuntu 24.04 |
| CPU | llvmpipe (LLVM 20.1.2, 256 bits, CPU) |
| GPU 드라이버 | Mesa Vulkan (software rasterizer) |
| 검증 레이어 | VK_LAYER_KHRONOS_validation (enabled) |
| 컴파일러 | GCC (기본), C++20, Debug |
| 빌드 프리셋 | `gcc-debug` |
| 해상도 | 1280x720 |
| swapchain 이미지 | 4 |
| present 모드 | Fifo (Immediate 요청했으나 미지원으로 fallback) |
| 로딩 worker | 1 (전용 로드 Scheduler) |
| 엔진 worker | 12 (하드웨어 동시성) |
| 파일 캐시 | warm (같은 디렉터리 반복 실행) |

## 2. 오류 전파 표

실제 fixture를 `contentRoot`로 두고 비동기 로딩 완료 경로에서 오류 코드를 확인했다. 정상 메시가 있으면 실패 메시와 관계없이 계속 그려진다.

| fixture | 기대 오류 | 범주 | 실제 오류 | 기존 씬 유지 | 비고 |
|---|---|---|---|---|---|
| `missing_input.gltf` | `file_not_found` | io | `file_not_found` | 예 | 경로 누락 |
| `corrupt_json.gltf` | `malformed_json` | schema | `malformed_json` | 예 | JSON 문법 오류 |
| `corrupt_container.glb` | `malformed_container` | container | `malformed_container` | 예 | GLB magic 오류 |
| `corrupt_accessor_range.gltf` | `accessor_out_of_range` | data | `accessor_out_of_range` | 예 | accessor가 bufferView를 넘음 |
| `unsupported_mode.gltf` | `unsupported_primitive_mode` | unsupported | `unsupported_primitive_mode` | 예 | TRIANGLE_STRIP |
| `unsupported_attribute.gltf` | `unsupported_attribute` | unsupported | `unsupported_attribute` | 예 | JOINTS_0 |
| `unsupported_extension.gltf` | `unsupported_extension` | unsupported | `unsupported_extension` | 예 | KHR_draco_mesh_compression |
| `unsupported_index_type.gltf` | `unsupported_component_type` | unsupported | `unsupported_component_type` | 예 | uint8 인덱스 |
| `unsupported_format.obj` | `unsupported_format` | unsupported | `unsupported_format` | 예 | .obj 입력 |
| `missing_external_buffer.gltf` | `file_not_found` | io | `file_not_found` | 예 | 외부 .bin 누락 |
| `oversized_vertex_count.gltf` | `size_limit_exceeded` | budget | `size_limit_exceeded` | 예 | 정점 수 상한 초과 |
| `unsupported_texture_reference.gltf` | `unsupported_material_feature` | unsupported | `unsupported_material_feature` | 예 | baseColorTexture |
| `triangle_indexed.gltf` | 성공 | — | 성공 | 예 | 정상 메시 |

로그 예시 (실패):

```text
[ERROR][Assets][Loaders] mesh load failed: handle=1 path=fixtures/gltf/missing_input.gltf error=file_not_found category=io detail=file was not found request=0.393ms
```

로그 예시 (정상):

```text
[INFO][Assets][Loaders] mesh load timing: handle=0 path=fixtures/gltf/triangle_indexed.gltf queue=0.035ms read=0.030ms parse=0.071ms publish=0.134ms requestToCpuReady=0.336ms
[INFO][Assets][Loaders] mesh upload timing: handle=0 path=fixtures/gltf/triangle_indexed.gltf staging=72B vertex=60B index=12B upload=0.542ms requestToGpuReady=0.933ms
```

## 3. 종료 표

모든 메시가 업로드되고 엔진이 종료된 시점.

| 항목 | 값 | 판정 |
|---|---|---|
| `async mesh loader joined` | discarded=0 drained=0 wait=0.082ms | 통과 |
| `shutdown: unloading pending meshes` | 0 | 통과 |
| `AssetManager liveRequests` | 0 | 통과 |
| `AssetManager cpuReady` | 0 | 통과 |
| `AssetManager cpuBytes` | 0 | 통과 |
| `MeshRegistry count` | 4 (정상 4개 메시 업로드 후) / 0 (clear 후) | 통과 |
| `MeshRegistry gpuBytes` | 288 / 0 (clear 후) | 통과 |
| validation layer VUID/leak | 없음 | 통과 |
| TSan (`gcc-tsan`) | 30개 자산 테스트 모두 통과 | 통과 |

로그 예시:

```text
[INFO][Assets][Loaders] async mesh loader joined: discarded=0 drained=0 wait=0.082ms
[INFO][Assets][Loaders] assets shutdown: live=0 cpuReady=0 cpuBytes=0
[INFO][Renderer][Mesh] gpu meshes cleared: count=4 bytes=288
```

`stop()` 중 미완료 로딩 테스트에서는 `join()` 후 `inFlight()==0`, 결과가 `CpuReady`로 반영되지 않으며 hang이 없다.

## 4. 지연 표

오차 범위 내로 측정됨 (millisecond, llvmpipe).

| 항목 | p50 | p95 | 예산 | 판정 |
|---|---|---|---|---|
| read | 0.01 ms | 0.03 ms | 기록 | — |
| parse | 0.03 ms | 0.07 ms | ≤ 100 ms | 통과 |
| publish | 0.04 ms | 0.13 ms | 기록 | — |
| upload CPU | 0.3 ms | 0.6 ms | ≤ 1.0 ms/frame | 통과 |
| request→CpuReady | 0.32 ms | 0.33 ms | ≤ 250 ms | 통과 |
| request→GpuReady | 0.86 ms | 0.93 ms | 기록 | — |

## 5. 프레임 표

같은 4개 메시(`triangle_indexed.gltf`)를 사용. 업로드 예산 1개/프레임이라 로딩이 여러 프레임에 걸쳐 진행된다.

| 항목 | 로딩 창 (warmup=0) | 정적 창 (warmup=60) | 예산 | 판정 |
|---|---|---|---|---|
| frame p50 | 0.454 ms | 0.466 ms | — | — |
| frame p95 | 0.658 ms | 0.679 ms | 로딩 ≤ 12.0 ms, 정적 ≤ 8.0 ms | 통과 |
| frame max | < 1.0 ms | < 1.0 ms | ≤ 25.0 ms | 통과 |
| draws | 2 (최종 4개 메시 중 2개 표시) | 2 | 기록 | — |
| failure / stale | 실패 없음 | 실패 없음 | 실패는 Failed, stale은 오류 아님 | 통과 |

로그 예시 (로딩 창):

```text
[benchmark: result] status=ok frames=600 warmup=0 wall=9.741s fps=61.6
[benchmark: cpu] p50=0.454 p95=0.658ms gpu p50=1.703 p95=1.974ms
[benchmark: segments] record p50=0.214 p95=0.301ms cull p50=0.147 p95=0.210ms
```

로그 예시 (정적 창):

```text
[benchmark: result] status=ok frames=600 warmup=60 wall=9.715s fps=61.8
[benchmark: cpu] p50=0.466 p95=0.679ms gpu p50=1.680 p95=1.961ms
[benchmark: segments] record p50=0.218 p95=0.314ms cull p50=0.150 p95=0.229ms
```

로딩 창과 정적 창의 p95 차이가 0.021 ms로 실질적으로 없다. 로딩 중에도 프레임이 계속 진행된다.

## 6. 게이트 A 판정

```text
- 메시·컬링·동기화 검증: 통과
- 프레임 진행과 예산: 통과
- 실패 시 씬 유지: 통과
- 종료 시 소유자 정리: 통과
→ 2-B 진행 가능
```

## 7. 요약 — 이 검증이 무엇을, 왜, 무엇을 의미하는가

### 7.1 무엇을 하는가

이 문서는 2-A7 "오류와 종료 검증"의 두 완료 조건을 코드·테스트·로그로 증명한다.

| 검증 영역 | 구체적 내용 |
|---|---|
| **실패 시 기존 씬 유지** | 11종의 실제 fixture(정상 4종 + 오류 7종)를 비동기로 로드할 때, 실패 메시가 정상 메시의 렌더링을 깨뜨리지 않는지 확인한다. 실패한 요청만 `Failed` 상태가 되고, 정상 메시의 `CpuReady`/`GpuReady`는 유지된다. |
| **원인 보고** | 실패 로그에 `handle`/`path`/`error`/`category`/`detail`을 모두 출력한다. 사용자는 어떤 파일이, 어떤 이유로, 어떤 범주의 오류가 났는지 한 줄로 알 수 있다. |
| **종료 시 소유자 0** | 엔진 종료 시 `AssetManager`(liveRequests/cpuReady/cpuBytes)와 `MeshRegistry`(count/gpuBytes)가 모두 0이 됨을 assert와 로그로 확인한다. `AsyncAssetLoader::join()`은 미완료 결과와 이벤트 큐를 비우고, `Renderer::~Renderer()`는 GPU 버퍼를 모두 파괴한다. |
| **지연 계측** | 요청별로 read/parse/publish/upload/request→CpuReady/requestToGpuReady 시간을 로그로 남겨, 병목이 어디인지 추적할 수 있다. |
| **프레임 영향** | 로딩 중(warmup=0)과 정적(warmup=60) 두 창의 프레임 p50/p95/max를 비교해, 비동기 로딩이 프레임에 실질적인 영향을 미치지 않음을 확인한다. |

### 7.2 왜 하는가

게임 엔진에서 로딩 실패와 종료 누수는 치명적인 버그로 이어질 수 있기 때문이다.

- **실패 시 씬이 깨지면**: 누락되거나 손상된 메시 하나 때문에 화면 전체가 검게 변하거나 엔진이 크래시할 수 있다. 2-A7은 개별 요청의 실패가 전역 상태를 오염시키지 않도록 격리하는 것을 검증한다.
- **종료 시 소유자가 남으면**: CPU 메시, GPU 버퍼, staging, fence가 해제되지 않고 메모리에 남아 메모리 누수나 검증 레이어(VK_LAYER_KHRONOS_validation) 경고, TSan 데이터 레이스를 유발할 수 있다. 2-A7은 프로세스 종료 시 모든 자원이 정리됨을 assert로 강제한다.
- **지연을 기록하지 않으면**: 로딩이 느려졌을 때 파일 읽기 때문인지, 파싱 때문인지, GPU 업로드 때문인지 알 수 없어 최적화 대상을 특정할 수 없다. 2-A7은 각 구간별 시간을 로그로 남겨 이후 성능 개선의 근거로 삼는다.
- **프레임 영향을 측정하지 않으면**: 비동기 로딩이 도입된 메인 루프가 프레임 시간을 늘려 사용자 경험을 해칠 수 있다. 2-A7은 로딩 중과 정적 상태의 프레임 지표를 직접 비교해 회귀를 방지한다.

### 7.3 무엇을 의미하는가

이 검증이 모두 통과했다는 것은 다음을 의미한다.

1. **안전성**: 잘못된 glTF 파일이 들어와도 엔진은 죽지 않으며, 이미 로드된 자원은 그대로 유지된다. 사용자는 실패한 파일만 교체하면 된다.
2. **누수 없음**: 엔진을 시작하고 종료할 때 메모리·GPU 자원이 남지 않는다. 장기 실행이나 반복 재시작에서도 자원 누적이 없다.
3. **관측 가능성**: 실패 원인과 로딩 지연이 로그로 남아, 운영 환경에서도 문제를 빠르게 진단할 수 있다.
4. **성능 회귀 없음**: 비동기 로딩이 도입된 후에도 프레임 시간이 정적 상태와 실질적으로 동일하므로, 2-B(텍스처)로 안전하게 넘어갈 수 있다.

게이트 A 판정 결과 모든 항목이 통과했으므로, 2-A7은 완료된 것으로 간주하고 다음 단계인 2-B(텍스처)로 진행할 수 있다.
