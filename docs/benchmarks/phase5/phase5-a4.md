# Phase 5 5-A4 — 바인드리스 측정

> 측정일: 2026-12-23  이 문서는 [phase5.md](../../roadmap/phase5.md) 5-A4의 산출물이다.
> 같은 카메라·콘텐츠(64개 오브젝트, 베이스 컬러 텍스처 4개)에서 재질 1개/8개/64개와
> bindless on/off를 비교한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| bindless가 descriptor bind를 줄이나? | 재질 8/64에서 `descriptor binds` **50 → 3** | per-texture set이 오브젝트마다 바뀌던 것을 set 1 한 번 bind로 합쳤다 |
| 재질 1개에서도 줄어드나? | **3 → 3** | 텍스처가 하나라 per-texture 경로도 set 1을 1회만 bind한다 |
| 프레임 중 힙 재할당이 있나? | 모든 조합 **0** | 재질 슬롯을 프레임 레인 로컬로 관리해 공유 힙을 재할당하지 않는다 |
| 출력이 같은가? | 세 재질 수 모두 `maxDiff=0` | bindless off의 96바이트 push constant·per-texture set 경로가 같은 프레임을 만든다 |
| 검증 오류는? | 모든 실행 **`[ERROR]` 0건** | 셰이더 계약과 descriptor 수명 검증을 통과했다 |
| 5-A4 완료 조건 | 비교 표·bindless `descriptor binds` 감소·힙 재할당 0 | **통과** |

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux WSL2 (WSLg, Wayland) |
| GPU | Microsoft Direct3D12 (Intel(R) Arc(TM) Graphics) — WSLg dzn Vulkan |
| 빌드 | GCC C++20 Debug (`build/gcc`) |
| 해상도 / swapchain | 1280x720 |
| present | `--present immediate` |
| 워밍업 / 측정 | 90 / 300 프레임 |
| 씬 | `--scene demo --materials N --instancing off --multidraw off` |
| 콘텐츠 | `content/` 나무·금속·붐박스·아보카도 텍스처 4개, 64×64 주기 배치의 64개 오브젝트 |
| 카메라 | 기본 데모 카메라(eye 0,2,4 → target 0,0,0) |
| 캡처 | 제시 프레임 389, PPM 비교 |

`--materials 1/8/64`는 모두 64개 오브젝트 배치를 쓰고, 오브젝트에 분배되는 재질 수만
바꾼다. 재질 0(미지정)은 기존 기본 데모(8개 오브젝트·4개 재질)를 유지한다.
재질 8/64가 같은 4개 텍스처를 돌려 써도 서로 다른 material key가 되도록 묶음마다
roughness를 0.002씩 다르게 둔다. 64번째 재질은 fallback 슬롯을 제외한 레인 로컬
재질 슬롯 63개에 맞추기 위해 같은 source의 직전 묶음과 키를 공유한다.

---

## 2. 지표 정의

| 지표 | 정의 |
|---|---|
| `descriptor binds` | 씬 패스 record 중 frame(set 0)·shadow(set 2)·set 1을 합친 `bindDescriptorSet` 횟수 |
| `material binds` | set 1만 bind한 횟수 |
| `descriptor updates` | 프레임 공통 uniform 슬롯 초기화와 텍스처 배열·per-texture set 기록 누적 수. 프레임 중에는 늘지 않는다 |
| `heap realloc` | `bindlessReallocations`. 고정 배열 힙은 생성 뒤 풀을 다시 할당하지 않아 0이다 |
| `bindless memory` | `bindlessMemoryBytes`. 힙 메타데이터 + 프레임 레인별 재질 UBO 바이트 |
| `peak GPU` | 실행 중 최대 GPU 메시·텍스처 바이트 |
| `cpu record` / `cpu submit` | 프레임 구간별 CPU 시간 p50 |
| `gpu frame` | timestamp 기반 GPU 프레임 시간 p50 |
| `cpu p50` | 전체 CPU 프레임 시간 p50 |

---

## 3. 측정 명령

```bash
BIN=build/gcc/apps/sandbox/sandbox
COMMON="--benchmark --scene demo --instancing off --multidraw off \
  --present immediate --warmup 90 --frames 300"

for m in 1 8 64; do
  for b in on off; do
    $BIN $COMMON --materials $m --bindless $b \
      --capture-frame 389 --capture m${m}_${b}.ppm \
      --report-json m${m}_${b}.json --log-level info
  done
done
```

각 실행은 한 번 측정했으며, 표의 값은 그 실행의 p50이다.
`--report-json`의 `features`, `settings.bindless`, `result.descriptorBinds`,
`result.bindlessReallocations`, `result.bindlessMemoryBytes`, `peak`가 같은 값을 남긴다.

---

## 4. 결과

| 재질 | bindless | descriptor binds | material binds | descriptor updates | heap realloc | bindless memory | peak GPU | cpu record p50 | cpu submit p50 | cpu p50 | gpu p50 |
|---:|:---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | on | 3 | 1 | 1088 | 0 | 33,408 B | 5,592,408 B | 2.769 ms | 0.091 ms | 4.210 ms | 2.451 ms |
| 1 | off | 3 | 1 | 18 | 0 | 0 B | 5,592,408 B | 2.784 ms | 0.096 ms | 4.276 ms | 2.444 ms |
| 8 | on | 3 | 1 | 1136 | 0 | 33,408 B | 22,369,620 B | 2.728 ms | 0.087 ms | 4.244 ms | 2.435 ms |
| 8 | off | 50 | 48 | 21 | 0 | 0 B | 22,369,620 B | 2.905 ms | 0.099 ms | 4.449 ms | 2.460 ms |
| 64 | on | 3 | 1 | 1136 | 0 | 33,408 B | 22,369,620 B | 2.787 ms | 0.093 ms | 4.310 ms | 2.443 ms |
| 64 | off | 50 | 48 | 21 | 0 | 0 B | 22,369,620 B | 2.832 ms | 0.098 ms | 4.323 ms | 2.458 ms |

- 재질 1개는 텍스처가 하나뿐이라 on/off 모두 set 1 bind가 1회이고 `descriptor binds`도 3으로 같다.
- 재질 8/64개는 오브젝트 순서상 4개 텍스처가 번갈아 바뀐다.
  per-texture 경로는 visible 48개 오브젝트에서 set 1을 48번 bind해 `descriptor binds=50`이지만,
  bindless는 파이프라인당 한 번만 bind해 3으로 줄었다.
  재질 8과 64의 `descriptor binds`가 같은 이유는 이 씬이 쓰는 텍스처가 4개라 per-texture set
  전환 횟수가 재질 핸들 수와 무관하기 때문이다.
- bindless on의 `descriptor updates`는 레인별 재질 UBO와 텍스처 배열 초기화 비용이며,
  프레임 기록 중에는 증가하지 않는다. off의 `descriptor updates`는 초기화 16회와
  업로드한 텍스처 수만큼의 set 기록이다.
- `bindless memory` 33,408 B는 힙 메타데이터와 프레임 레인별 재질 UBO(16 × 2,048 B)이고,
  off에서는 bindless 힙·재질 배열을 만들지 않아 0이다. `peak GPU`는 두 모드에서 같다.
- `heap realloc`은 모든 조합에서 0이다. 5-A4에서 재질 인덱스를 프레임 레인 로컬 슬롯으로
  관리하도록 고쳐 64재질과 여러 in-flight 프레임이 겹쳐도 공유 힙을 재할당하거나 가득 채우지 않는다.

---

## 5. 검증

- 세 재질 수 모두 bindless on/off 캡처를 `tools/compare_frames.py`로 비교해 `maxDiff=0`,
  921600픽셀 중 차이 0픽셀을 확인했다.
- 모든 실행 `exit 0`, `[ERROR]` 0건, `pipelineCreates=0`이다.
- bindless off 경로는 `scene_pertexture.vert` / `scene_pertexture_instanced.vert` /
  `scene_pertexture.frag`와 96바이트 `PerTextureObjectPushConstants`를 쓰며,
  SPIR-V 계약 검증이 단일 `sampler2D`, MaterialBuffer 부재, 96바이트 push constant를 확인한다.
- 이전 `drawMulti` 검증(`--scene objects --objects 12 --instancing off --multidraw on`)과
  `--scene shadow-fixture --shadow on`은 bindless on/off 모두 캡처 `maxDiff=0`을 유지했다.
- 단위 테스트는 `nxt_renderer_tests` 119/119, `nxt_engine_tests` 31/31,
  `nxt_sandbox_tests` 30/30가 통과했다.

---

## 6. 한계

- 측정은 Debug 빌드와 WSLg dzn 환경에서 수행했다. 절대 CPU/GPU 시간보다 같은 조건 안의
  `descriptor binds`·갱신 횟수·재할당 0 같은 불변식과 상대 비교로 판단한다.
- 기본 데모 `--materials` 월드는 콘텐츠 메시를 64번 비동기 요청하면 로더 in-flight 한도(8)에
  걸리므로, 5-A4 측정 월드는 단위 삼각형 64개에 콘텐츠 텍스처 4개를 분배하는 방식으로 구성했다.
- 64개 오브젝트 중 화면에 보이는 개체는 48개다. 숨겨진 16개는 재질 등록·draw 대상이 아니다.
- 고정 재질 배열은 fallback 1슬롯과 사용자 슬롯 63개로, 한 프레임 레인에서 고유 재질 63개를
  넘으면 fallback으로 처리한다.
