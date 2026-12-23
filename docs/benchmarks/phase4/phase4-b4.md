# Phase 4 4-B4 — 재질·조명 측정

> 측정일: 2026-12-17  이 문서는 [phase4.md](../../roadmap/phase4.md) 4-B4의 산출물이다.
> 같은 카메라·콘텐츠·오브젝트 8개에서 재질 1개/8개와 조명 on/off의 프레임 비용, 재질 바인딩·descriptor 갱신·파이프라인 수를 비교한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 재질 수가 늘면 재질 바인딩이 늘어나나? | `material binds` **1 → 8** (draws 8 고정) | 8개 재질은 4개 텍스처 set을 공유하지만 오브젝트 순서상 set이 번갈아 바뀌어 bind 호출은 8회다 |
| 재질 수가 늘면 descriptor 갱신이 늘어나나? | **18 → 21** (300프레임 동안 같은 값) | 16개 프레임 uniform 슬롯 + fallback 1 + 업로드 텍스처 1/4. 프레임마다 반복되지 않고 재질 8개에 비례하지 않는다 |
| 파이프라인은 늘어나나? | `pipelines=2`, `pipelineCreates=0` (모든 조합) | 재질 스칼라는 push constant이므로 재질 유무·개수와 무관하게 파이프라인 캐시가 유지된다 |
| 조명 on/off와 재질 수가 CPU record를 바꾸나? | `record p50` **0.354~0.381ms** | 네 조합 모두 반복 편차 안이며 8 draw의 기록 비용은 거의 같다 |
| GPU frame 비용은? | `gpu p50` **1.001~1.045ms** | 8개 오브젝트의 작은 씬이라 반복 편차가 재질·조명 차이보다 크다 |
| 4-B4 완료 조건 | 비교 표·프레임 중 파이프라인 생성 0·descriptor 비반복 확인 | **통과** |

핵심 한 줄: **"재질 8개에서도 파이프라인과 descriptor 갱신은 재질 수만큼 폭발하지 않고, 프레임마다 반복되지 않는다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux 6.18.58.1-microsoft-standard-WSL2 (WSLg, Wayland/libdecor) |
| GPU | Microsoft Direct3D12 (Intel(R) Arc(TM) Graphics) — WSLg dzn Vulkan (비conformant 경고 있음) |
| 빌드 | Clang 18.1.3, C++20, RelWithDebInfo (`NXT_BUILD_TESTS=OFF`, `-O2 -g -DNDEBUG`) |
| 검증 레이어 | OFF (성능 측정). 정확성은 Debug 빌드(검증 레이어 ON) 결과를 인용한다(§5) |
| 해상도 / swapchain | 1280x720 / images=4 |
| present 요청 | immediate (드라이버가 Fifo로 폴백, 60fps 상한) |
| 깊이 형식 | `D32_SFLOAT_S8_UINT`, 깊이 테스트 `LESS`, 깊이 쓰기 on |
| 워밍업 / 측정 | 60 / 300 프레임 |
| 반복 | 조합마다 3회, 표의 값은 중앙값 |
| 콘텐츠 | 기본 데모 `content/` (나무 상자·금속 구·붐박스·아보카도, fixture hash `4fd76c7f84e1eb0b`) |
| 오브젝트 | 8개 고정 (4개 콘텐츠 배치를 두 번째 행에 축소 배치) |
| 카메라 | eye=(0,2,4), target=(0,0,0), up=+Y, FOV 60°, near 0.1, far 100 |

- `--materials N`을 주면 오브젝트 수를 8개로 고정하고 재질만 바꾼다.
  `--materials 1`은 8개 오브젝트가 재질 1개를 공유하고, `--materials 8`은 8개 오브젝트가 재질 8개를 하나씩 쓴다.
- 같은 텍스처 경로는 한 번만 요청해 CPU 핸들을 공유한다.
  입문용 기본 데모(`--materials` 미지정)는 4-B4 측정 당시 4개 오브젝트·4개 재질 경로를 썼다.
  현재 기본 데모는 8개 오브젝트·4개 재질과 바닥면을 쓴다.
- 이 호스트의 GCC 13.3 `-O2` 빌드는 변경과 무관한 기존 `Mat4` 곱셈 벡터화 경로에서 정렬 예외로 종료되어,
  같은 RelWithDebInfo 최적화 수준의 Clang 18.1.3으로 측정했다.

---

## 2. 지표 정의

| 지표 | 정의 | 읽는 법 |
|---|---|---|
| `draws` | 마지막 측정 프레임의 draw call 수 | 네 조합 모두 8로 고정 |
| `material binds` | 마지막 측정 프레임에 set 1(base color 텍스처)을 bind한 횟수 | set이 바뀔 때만 센다 |
| `descriptor updates` | 마지막 측정 프레임까지 누적한 descriptor 기록 수 | 프레임 uniform 16슬롯 + fallback 1 + 업로드 텍스처 수. 프레임 중 늘지 않는다 |
| `pipeline count` | 살아 있는 씬 파이프라인 수 | 단위 삼각형용 1 + 인덱스 메시용 1 |
| `pipeline creates` | 마지막 측정 프레임 기록 중 새로 만든 파이프라인 수 | 계약상 0 |
| `cpu record` | `record` 구간 p50/p95 (명령 기록 시간) | 재질 바인딩·draw 제출 비용 |
| `gpu frame` | timestamp query로 잰 GPU 프레임 p50/p95 | 셰이딩·래스터 비용 |

`descriptor updates`는 재질 수가 아니라 생성 시 초기화한 set 0 슬롯(16회)과 실제 업로드한 텍스처 수의 합이다.
`material binds`는 재질 레코드 수가 아니라 set 1 bind 호출 수이므로, 같은 텍스처 set을 쓰는 재질은 연속 draw에서 다시 bind하지 않는다.

---

## 3. 측정 명령

```bash
cmake -S . -B build/bench-clang -G Ninja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNXT_BUILD_TESTS=OFF \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_CXX_STANDARD=20 -DCMAKE_CXX_STANDARD_REQUIRED=ON
cmake --build build/bench-clang --target sandbox -j22

BIN=build/bench-clang/apps/sandbox/sandbox
COMMON="--benchmark --frames 300 --warmup 60 --present immediate --log-level info"

for m in 1 8; do
  for lighting in on off; do
    $BIN $COMMON --materials $m --lighting $lighting
  done
done
```

각 명령을 3회 실행하고, 표의 값은 3회의 중앙값이다.
`--report-json PATH`를 함께 주면 `settings.materials`와 `result.materialBinds/descriptorUpdates/pipelines/pipelineCreates`를 같은 값으로 남긴다.

---

## 4. 결과

### 4.1 재질 1개/8개 × 조명 on/off

| 재질 | 조명 | draws | material binds | descriptor updates | pipelines | pipeline creates | cpu p50 | cpu p95 | record p50 | record p95 | gpu p50 | gpu p95 |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | on | 8 | 1 | 18 | 2 | 0 | 0.929ms | 1.284ms | 0.360ms | 0.583ms | 1.016ms | 2.689ms |
| 1 | off | 8 | 1 | 18 | 2 | 0 | 0.912ms | 1.289ms | 0.354ms | 0.588ms | 1.001ms | 1.125ms |
| 8 | on | 8 | 8 | 21 | 2 | 0 | 0.949ms | 1.401ms | 0.379ms | 0.617ms | 1.045ms | 1.258ms |
| 8 | off | 8 | 8 | 21 | 2 | 0 | 0.961ms | 1.410ms | 0.381ms | 0.585ms | 1.031ms | 1.975ms |

- 네 조합 모두 `draws=8`로 가시 집합이 같다.
- `material binds`는 재질 1개에서 1, 재질 8개에서 8이다.
  재질 8개는 나무·금속·붐박스·아보카도 텍스처 4개를 두 번씩 돌려 쓰므로, 오브젝트 순서에 따라 set 1이 8번 바뀐다.
  재질 수 8에 대해 서로 다른 재질 텍스처 set은 4개 이하다.
- `descriptor updates`는 재질 1개에서 18, 8개에서 21이다.
  - 내역: set 0 프레임 uniform 슬롯 16회 + fallback 흰색 텍스처 1회 + 업로드된 base color 텍스처 1회 또는 4회.
  - 300프레임을 돌아도 값이 그대로이며, 3회 반복에서도 18/21로 같다.
  - 재질 8개가 텍스처 8장을 새로 올리는 것이 아니라 경로가 같은 텍스처를 공유하므로, 갱신 수가 재질 수에 비례하지 않는다.
  - 재질 4개인 기본 데모 기준선(`descriptorUpdates=21`)과도 같은 수준이다.

### 4.2 파이프라인과 재질 바인딩

- 씬 파이프라인은 단위 삼각형용 1개와 인덱스 메시용 1개로 항상 2개다.
  재질 스칼라(base color factor·metallic·roughness)는 push constant로 넘기므로 파이프라인 키에 재질 값이 들어가지 않는다.
- `pipelineCreates=0`은 네 조합 모두의 마지막 측정 프레임에서 확인했다.
  워밍업 60프레임이 끝나기 전에 파이프라인 생성이 끝나므로 측정 구간에는 생성이 없다.
- 재질 8개에서도 파이프라인이 8개가 되지 않았고, 재질별 descriptor set을 새로 만들지 않는다.

### 4.3 CPU record와 GPU frame

- `cpu record` p50은 0.354~0.381ms로 네 조합이 약 0.03ms 안에 있다.
  재질 1개/8개와 조명 on/off 모두 8 draw의 기록 경로가 같기 때문이다.
- `gpu p50` 중앙값은 1.001~1.045ms다.
  이 소규모 8 오브젝트 씬에서는 반복 편차가 조명·재질 차이보다 커서,
  이 표만으로 GPU 셰이딩 차이를 단정하지 않는다.
- 모든 측정값은 60fps 예산 16.7ms 안에 있다.

---

## 5. 검증

- Debug 빌드(검증 레이어 ON, dzn)에서 네 조합(`--materials 1/8` × `--lighting on/off`)을 각 30프레임 실행했다.
  네 실행 모두 `exit 0`, `[ERROR]` 0건, VUID/검증 오류 0건이며, 결과 줄은 RelWithDebInfo 측정과 같은
  `materialBinds=1/8`, `descriptorUpdates=18/21`, `pipelines=2`, `pipelineCreates=0`을 보였다.
- `--materials` 옵션 파싱·조합 거부 테스트를 추가했고, `nxt_sandbox_tests`(17/17), `nxt_engine_tests`(28/28)와
  전체 기본 테스트 `ctest --preset gcc -L default`(514/514)가 통과했다.
- `--materials` 미지정 기본 데모는 4-B4 측정 당시 메시 4·텍스처 4·재질 4로 기존 경로를 유지했다.
  캡처 프레임 9의 해시가 `84872ef466c40882`로 이전 기본 데모와 같았다. 현재 기본 데모는 8개 오브젝트·4개 재질과 바닥면으로 바뀌었다.

---

## 6. 4-B4 완료 조건 판정

| 완료 조건 | 판정 | 근거 |
|---|---|---|
| 재질 수에 따른 비용 표가 있다 | 통과 | §4.1 재질 1/8 × 조명 on/off × 3회 중앙값 표 |
| 프레임 중 파이프라인 생성이 0이다 | 통과 | 모든 조합 `pipelineCreates=0` |
| descriptor 갱신 수가 재질 수에 비례해 매 프레임 반복되지 않는다 | 통과 | `descriptorUpdates` 18/21 고정. 16 슬롯은 초기화 시 1회, 텍스처는 업로드 시 1회씩이며 재질 8개에 대해 4회만 증가 |

---

## 7. 한계

- GPU가 dzn 기반 WSLg 환경이라 절대 수치보다 같은 환경 안의 비교와 불변식(`materialBinds`·`descriptorUpdates`·`pipelineCreates`)으로 판정했다.
- 8개 오브젝트의 작은 씬이라 GPU p50 차이는 반복 편차 범위 안이다.
  더 큰 재질·오브젝트 씬의 GPU 셰이딩 비용은 4-D 이후 배칭·인스턴싱 측정에서 다시 본다.
- 로딩 기본 예산은 in-flight 8, 업로드 16 MiB/프레임, 4회/프레임이다.
  메시 업로더의 단일 업로드 상한도 16 MiB로 맞췄고, 텍스처 업로더는 16 MiB 상한을 그대로 쓴다.
- GCC 13.3 RelWithDebInfo 빌드의 기존 `Mat4` 벡터화 문제는 이 단계 범위 밖이므로 수정하지 않았다.
  측정은 Clang 18.1.3 RelWithDebInfo로 수행했다.
