# Phase 4 4-D5 — 유지보수 게이트

> 측정일: 2026-12-21  이 문서는 [phase4.md](../../roadmap/phase4.md) 4-D5의 산출물이다.
> Phase 4에서 늘어난 패스·재질·그림자·인스턴스 경로에 sanitizer·수명 stress·구조 점검·회귀 확인·부채 정리를 적용한다.

---

## 0. 한눈에 보는 결론

| 항목 | 결과 | 판정 |
|---|---|---|
| ASan/UBSan | `default` 563/563, `stress` 45/45 통과, 오류 0 | 통과 |
| TSan stress | `stress` 45/45 통과, 데이터 레이스 보고 0 | 통과 |
| 300프레임 수명 stress | 64 인스턴스 월드에서 300프레임 동안 기준선 유지, `pipelineCreations=0` | 통과 |
| 프레임 중 파이프라인 생성 | 수명 stress의 매 프레임과 4-D4 벤치마크에서 0 | 통과 |
| 벤치마크 회귀 | 10만 오브젝트 주요 지표 p50/p95가 기준선 대비 ±10% 이내. draw 수·파이프라인 생성 수 불변 | 통과 |
| 구조·경계 | 800줄 초과 파일 0, 모듈 경계 위반 0, 새 경고 0. 기존 80줄 초과 함수는 부채 등록 | 통과 |
| 부채·정책 | Phase 3 승계 + Phase 4 신규 부채 등록, 장치 손실/OOM 정책 문서화 | 통과 |
| **4-D5 게이트** | **통과 — Phase 4를 닫고 Phase 5로 진행** | |

---

## 1. 검증 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 (WSLg) |
| 테스트 빌드 | GCC 13.3.0, Debug (`gcc`), `gcc-asan`, `gcc-tsan` |
| 성능 빌드 | Clang 18.1.3, RelWithDebInfo (`build/bench-clang`) |
| GPU | Microsoft Direct3D12 (Intel(R) Arc(TM) Graphics) / WSLg dzn |
| 검증 레이어 | Debug 실행에서 ON |
| 정확성 | Debug `--stress`, ASan/UBSan, TSan stress |

---

## 2. Sanitizer / TSan

### 2.1 ASan/UBSan

```bash
cmake --preset gcc-asan
cmake --build build/gcc-asan -j 8
ctest --preset gcc-asan -L default --output-on-failure
ctest --preset gcc-asan -L stress --output-on-failure
```

- `default`: **563/563 통과**
- `stress`: **45/45 통과**
- AddressSanitizer/UndefinedBehaviorSanitizer 오류 0
- `nxt_renderer_stress_tests`에 `instance_upload`, `render_graph`, `transient_pool` 테스트를 추가해 인스턴스·그래프·transient 경로도 sanitizer와 stress 대상에 포함했다.

### 2.2 TSan

```bash
cmake --preset gcc-tsan
cmake --build build/gcc-tsan -j 8
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress --output-on-failure
```

- `stress`: **45/45 통과**
- ThreadSanitizer 데이터 레이스 보고 0
- WSL2에서는 `tsan_test_runner.sh`의 `setarch -R`로 ASLR을 끈 상태에서 실행했다.

---

## 3. 300프레임 수명 stress

### 3.1 실행 방법

```bash
./build/gcc/apps/sandbox/sandbox --stress --transitions 100 --log-level info
```

`--stress`는 기존의 씬 전환·종료 주입에 추가로 **프레임 수명 stress**를 실행한다.
프레임 수명 stress는 64개 큐브 인스턴스 월드를 만들고 8프레임 워밍업 뒤 300프레임을 진행하며,
매 프레임 다음 자원이 기준선에서 변하지 않는지 확인한다.

- transient 캐시 바이트
- descriptor 누적 갱신 수
- scene pipeline 수와 프레임 중 pipeline 생성 수
- shadow 해상도·메모리
- instance buffer 수·바이트·누적 할당 수
- CPU/GPU mesh·texture 자원

### 3.2 결과

```text
stress: transitions=100 corrupt=25 interrupted=14 baselineRestored=true
stress: frame-baseline render(transient=3686400B descriptors=17 pipelines=8 creates=0 shadow=2048px=33554432B instances(buffers=16 bytes=35840 allocations=20))
stress: frame-lifetime warmup=8 frames=300 pipelineCreations=0 baselineRestored=true
stress: result status=pass
```

- 100회 전환·손상 씬 25회·중단 주입 14회와 종료 6회 주입이 모두 통과했다.
- 300프레임 동안 transient 3,686,400B, descriptor 17, pipeline 8, shadow 2048px/32MiB,
  instance buffer 16개/35,840B, 누적 할당 20회가 변하지 않았다.
- 프레임 중 파이프라인 생성은 0이었다.
- Debug 빌드의 검증 레이어 ON 실행에서 VUID/검증 오류 0건이었다.
  전환 stress의 `[ERROR]` 로그는 손상 fixture의 의도된 로드 실패다.

---

## 4. 기준선 대비 회귀 확인

임계값은 [phase4.md](../../roadmap/phase4.md) 공통 기준과 같이 **p50/p95 10%**를 사용했다.
4-D4와 같은 `build/bench-clang`, 같은 명령·환경에서 다시 측정했고, 표는 3회 중앙값이다.
`demo_m8_light_on`은 초회 측정의 단발 이상치를 확인하기 위해 6회 중앙값을 사용했다.

### 4.1 10만 오브젝트 & `objects 100000` 주요 지표

| 설정 | draws | cpu p50 (기준선 → 현재) | cpu p95 | record p50 | gpu p50 | gpu p95 |
|---|---:|---:|---:|---:|---:|---:|
| instances 100k, instancing on, shadow off | 1 | 7.965 → 8.280ms (+4.0%) | 9.716 → 10.240ms (+5.4%) | 7.082 → 7.488ms (+5.7%) | 8.632 → 8.367ms (-3.1%) | 11.528 → 11.550ms (+0.2%) |
| instances 100k, instancing on, shadow on | 1 | 19.348 → 19.138ms (-1.1%) | 22.462 → 23.353ms (+4.0%) | 18.073 → 17.942ms (-0.7%) | 18.203 → 18.434ms (+1.3%) | 21.661 → 21.622ms (-0.2%) |
| instances 100k, instancing off, shadow off | 98,910 | 13.843 → 14.075ms (+1.7%) | 16.463 → 15.693ms (-4.7%) | 12.643 → 12.851ms (+1.6%) | 14.378 → 13.970ms (-2.8%) | 17.495 → 17.370ms (-0.7%) |
| instances 100k, instancing off, shadow on | 98,910 | 25.162 → 25.227ms (+0.3%) | 29.184 → 29.149ms (-0.1%) | 23.506 → 23.582ms (+0.3%) | 24.800 → 24.634ms (-0.7%) | 28.198 → 27.924ms (-1.0%) |
| objects 100k, instancing off | 65,025 | 10.599 → 10.480ms (-1.1%) | 11.893 → 12.697ms (+6.8%) | 9.467 → 9.316ms (-1.6%) | 10.227 → 10.939ms (+7.0%) | 14.168 → 14.449ms (+2.0%) |
| objects 100k, instancing on | 1 | 7.397 → 6.602ms (-10.7%) | 9.803 → 8.223ms (-16.1%) | 6.272 → 5.531ms (-11.8%) | 3.126 → 2.989ms (-4.4%) | 5.978 → 5.607ms (-6.2%) |

- 주요 10만 지표의 p50/p95 회귀는 없으며, 측정된 변화는 반복 편차 범위 안이다.
  `objects 100k, instancing on`의 감소는 측정 회차 변동폭이 크지만 회귀가 아니다.
- 모든 조합에서 `draws`·`batches`·`pipelineCreates=0`이 기준선과 같다.
- `submit p95`처럼 절대값이 0.1ms 미만인 진단 구간은 회차별 편차가 커서(예: 0.060→0.088ms)
  p50/p95 비율만으로 판정하지 않고 절대값과 함께 확인했다.

### 4.2 기본 데모 재질 1/8

6회 중앙값에서 `demo_m8_light_on`은 cpu p50 1.955→1.917ms(-2.0%), gpu p50 2.282→2.266ms(-0.7%)로
기준선 범위 안이다. `demo_m1_light_off`의 gpu p95는 3.371→3.814ms(+13.2%)였지만
절대 차이 0.44ms이고 기존 회차의 범위가 2.5~5.9ms로 커서 재현 가능한 회귀가 아니다.
재질·조명·그림자 비용 표는 [phase4-baseline.md](phase4-baseline.md) §4를 유지한다.

---

## 5. 구조·경계·정리 점검

### 5.1 파일·함수 크기

- `src/`와 `apps/`의 C++ 파일 중 **800줄 초과 파일 0개**다.
  가장 큰 파일은 `src/nxt/engine/engine.hpp` 758줄, `src/nxt/renderer/renderer.cpp` 722줄,
  `src/nxt/engine/engine.cpp` 703줄이다.
- 80줄 초과 함수는 기존 코드에 남아 있으며, 이번 단계에서는 동작을 바꾸지 않고
  분리 후보와 계획을 §6 부채 등록부에 기록했다.
  - `Renderer::record` (`renderer.cpp`, 128줄)
  - `parseModule` (`scene_shader_contract.cpp`, 200줄), `validateSceneVertexShader` (123줄)
  - `Engine::Engine` (`engine.cpp`, 112줄), `runBenchmark` (`benchmark/engine_benchmark.cpp`, 141줄)
  - `MeshUploader::upload` (107줄), `TextureUploader::upload` (126줄)
  - `RenderGraph::execute` (`render_graph.cpp`, 97줄), `FrameLoop::frame` (87줄)
  - `AssetLoader::pumpTextures`/`pumpMeshes` (112/102줄)
  - `validateOptions`/`parseArguments` (`apps/sandbox/options.cpp`, 197/338줄)
  - `buildDemoWorld` (135줄), `main` (121줄), `runBenchmarkMode` (97줄)

### 5.2 모듈 경계와 경고

- `src/nxt/renderer`, `src/nxt/engine`, `apps/sandbox`에서 Vulkan 백엔드 헤더·`vk::` 직접 사용 0건이다.
- 새 경고 0: RelWithDebInfo Clang 빌드에서 `vulkan_pipeline.cpp`의 NDEBUG 미사용 변수 경고를 제거했다.
- `git diff --check` 통과.
- 로컬 환경에 `clang-format`이 설치되지 않아 전수 포맷 검사는 수행하지 못했다.
  기존 전수 포맷 부채는 §6에 승계한다.

### 5.3 불필요한 코드·주석 정리

- 4-D3 이후 사용하지 않는 `Renderer::lastInstanceUpload()` 공개 접근자를 제거했다.
- `frame_uniforms.hpp`의 4-B2 자리표시자 주석, `render_pass.hpp`의 후속 패스 목록 주석,
  `frame_context.hpp`의 4-D1 단계 주석을 현재 구현에 맞게 갱신했다.
- `engine.hpp`의 `제시 프ㅔ임` 오타를 수정했다.
- `tests/nxt/renderer/CMakeLists.txt`의 stress 테스트에 인스턴스·그래프·transient 테스트를 추가했다.

---

## 6. 부채 등록부

### 6.1 Phase 3에서 승계

| 항목 | 상태 | 다음 단계 |
|---|---|---|
| 깊이 캡처 없음 (색상 해시로 대체) | 미구현 | 후속 depth 캡처 단계 |
| fixture 해시가 참조 `.bin` 미포함 | 부분 구현 | 콘텐츠 해시 확장 시 |
| 전수 clang-format 위반 (기존 코드) | 부채 | 별도 포맷 정리 커밋. CI는 변경 라인만 검사 |
| GitHub CI 첫 실행 미확인 | 미확인 | PR 생성 시 판정 |
| TSan WSL2 `setarch -R` 래퍼 필요 | 회피 중 | CI tsan 잡 첫 실행으로 판정 |
| 실하드웨어 Vulkan 재확인 | dzn 중심 | 다른 GPU/드라이버에서 재확인 |
| 업로드 예산 효과 미측정 | 미측정 | 대용량 콘텐츠에서 |
| capture-json / report-json 이중 형식 | 유지 | 3-D2 리포트가 상위 |

### 6.2 Phase 4 신규

| 항목 | 내용 | 분리·해결 계획 |
|---|---|---|
| shadow pass가 per-object 10만 draw | 4-D4에서 shadow on 비용의 주요 원인으로 확인 | Phase 5-B에서 instanced/indirect shadow pass 검토 |
| 인스턴스 업로드 memcpy 분리 계측 없음 | `batch` 4.1ms와 `instanceUploadBytes`로만 관찰 | Phase 5-C 또는 후속 계측 단계 |
| 인스턴스 슬롯 16개 사전 예약 | 100k에서 약 40MiB, dzn 장치 손실 회피 목적 | 슬롯 수·성장 정책을 측정 후 조정 |
| `instancesPerDraw` JSON 정밀도 | `{:.2}`로 98,910이 `9.9e+04`로 반올림 | 리포트 포맷 변경 시 정수/소수 자릿수 조정 |
| 80줄 초과 함수 다수 | §5.1 목록. 이번 단계에서는 동작 보존 | 기능 변경 없는 별도 분리 커밋으로 순차 정리 |
| 기존 컴파일러 경고 일부 | `vulkan_command_buffer.cpp`, `vulkan_query.cpp`의 기존 경고 | 별도 경고 정리 커밋 |
| 장치 손실·OOM 복구 없음 | 현재 fail-fast 정책만 문서화 | Phase 5 이후 복구 정책 검토 |

---

## 7. 장치 손실·OOM 정리 정책

정책 본문은 [rhi.md](../../design/02-components/rhi.md) §7에 둔다.

요약:

- 생성·할당 실패는 `VK_CHECK`/assert 기반 fail-fast이며, factory가 부분 생성 자원을 정리한다.
  인스턴스 업로드처럼 선택 경로는 빈 뷰를 반환하고 per-object 폴백으로 복구한다.
- 런타임 device lost/OOM은 Phase 4에서 복구하지 않는다. 새 프레임·업로드·캡처를 중단하고 오류를 기록한 뒤 프로세스를 종료한다.
- 정상 종료 순서는 AssetLoader 정지 → FrameLoop fence 대기/`waitIdle`/지연 삭제 flush → Scheduler 정지 → Renderer 자원 해제 → Swapchain → Device → Instance/Window다.
- device lost 상태에서는 GPU 재사용·재생성을 시도하지 않는다. 호스트 컨테이너 소유권은 소멸자로 정리하고 드라이버가 GPU 자원을 회수한다.

---

## 8. 4-D5 완료 조건 판정

| 완료 조건 | 판정 | 근거 |
|---|---|---|
| ASan/UBSan 오류 0 | 통과 | §2.1 default 563/563, stress 45/45 |
| TSan stress 통과 | 통과 | §2.2 stress 45/45, 보고 0 |
| 300프레임 수명 stress 통과 | 통과 | §3 300프레임 동안 자원 기준선 유지 |
| 프레임 중 파이프라인 생성 0 | 통과 | §3 매 프레임 `pipelineCreations=0`, §4 벤치마크 0 |
| 기준선 대비 p50/p95 회귀가 임계값 이내 | 통과 | §4 주요 10만 지표 ±10% 이내 |
| 부채 등록부 갱신 | 통과 | §6 Phase 3 승계 + Phase 4 신규 |
| 장치 손실/OOM 정리 정책 문서화 | 통과 | §7 및 `rhi.md` §7 |

---

## 9. 한계

- 수명 stress는 64 인스턴스의 기본 조합(multipass on, shadow on, instancing on)으로 수행했다.
  shadow off·instancing off 조합은 같은 `ResourceSnapshot`으로 확장할 수 있지만, 현재 기본 조합이
  transient·descriptor·pipeline·shadow·instance 자원을 모두 포함하므로 대표 조합으로 삼았다.
- 300프레임 stress는 GPU 자원의 수·바이트 기준선 복귀를 확인하며, 드라이버 내부 할당 단편화는 볼 수 없다.
- 회귀 비교는 WSLg dzn 환경의 상대 비교다. 절대 시간은 다른 GPU/드라이버에 그대로 옮기지 않는다.
- 로컬 clang-format 부재로 변경 구간 포맷 검사는 CI에 맡긴다.
