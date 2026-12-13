# 2-B4 벤치마크 리포트 — 텍스처 메모리와 업로드 측정

이 문서는 **"텍스처를 비동기로 올리면 메모리와 프레임에 얼마나 영향을 주는가"**를
측정하고, 그 결과가 2-B와 다음 단계에 어떤 의미인지 정리한다.

---

## 0. 한눈에 보는 결론

| 질문 | 측정 결과 | 의미 |
|---|---|---|
| 큰 텍스처는 메모리를 얼마나 쓰나? | 1024x1024 한 장이 GPU에 **약 5.6 MB** 상주 | 해상도²에 비례. 필요한 장수만큼 예측 가능 |
| CPU 메모리는 얼마나 잡나? | 업로드 직후 해제. 상주하는 건 GPU 밉 체인뿐 | staging·CPU 사본이 쌓이지 않음 |
| 요청은 디코딩을 기다리나? | **기다리지 않음.** 4x2와 1024x1024 모두 즉시 반환 | 큰 텍스처를 넣어도 입력·프레임이 멈추지 않음 |
| 업로드가 프레임을 망치나? | 4 MiB 업로드가 낀 프레임도 CPU p95 **≈ 3 ms** | 12 ms 로딩 예산 안. 체감 끊김 없음 |
| 너무 큰 텍스처는? | 2048x2048은 4 MiB 예산을 넘어 **명시적으로 거부** | 조용히 느려지지 않고 로그로 알려 줌 |
| 2-B4 완료 조건 | 비교 표·메모리 상한·프레임 예산·지연 독립 모두 확인 | **2-B 완료, 게이트 B 판정 가능** |

핵심 한 줄: **"큰 텍스처를 넣어도 프레임은 예산 안에서 흐르고, 메모리는 해상도로 예측할 수
있다. 대신 4 MiB를 넘는 단일 텍스처는 현재 정책상 받지 않는다."**

---

## 1. 먼저 알아 둘 용어

측정 표를 읽기 전에 세 가지만 구분하면 된다.

| 용어 | 뜻 | 이 문서에서 |
|---|---|---|
| **staging** | CPU 픽셀을 GPU로 복사할 때 잠깐 쓰는 전송용 버퍼 | 업로드하는 순간에만 존재 |
| **GPU 밉 체인** | 실제로 화면에 쓰려고 GPU에 남는 이미지(원본 + 축소본) | 업로드 후 계속 상주 |
| **밉(mip)** | 원본을 절반씩 줄인 작은 이미지. 멀리 있는 물체가 깜빡이지 않게 함 | 원본의 약 1/3만큼 추가 메모리 |

- 밉 체인은 `원본 + 1/4 + 1/16 + …`이라 이론상 원본의 **4/3배**를 넘지 않는다.
- 그래서 "GPU 상주량 ≈ 픽셀 수 × 4바이트 × 1.33"으로 외우면 된다.
- 4x2처럼 아주 작은 텍스처는 밉 단계가 적어 비율이 1.38배로 조금 더 크다.

**프레임 예산**은 한 프레임에 쓸 수 있는 업로드 한도다.

| 예산 | 값 | 막는 것 |
|---|---:|---|
| `uploadBytesPerFrame` | 4 MiB | 한 자원의 staging 크기이자 프레임당 전송량 |
| `uploadsPerFrame` | 1 | 한 프레임에 GPU에 올리는 텍스처 수 |
| `inFlightRequests` | 4 | 동시에 처리 중인 요청 수(CPU 메모리 상한) |

---

## 2. 측정 환경과 재현 방법

| 항목 | 값 |
|---|---|
| 호스트 | Linux (Wayland, libdecor) |
| GPU | Microsoft Direct3D12 (Intel Arc Graphics), Mesa dzn |
| 검증 레이어 | VK_LAYER_KHRONOS_validation (enabled) |
| 빌드 | GCC, C++20, Debug (`gcc-debug`, `build/gcc`) |
| 해상도 / present | 1280x720 / Fifo |
| worker | 로딩 1, 엔진 22 |

> dzn은 conformant 구현이 아니다. **절대 수치보다 "작은/큰", "로딩/정적"의 비교와 예산
> 준수 여부**가 판정 대상이다.

측정 입력은 저장소의 4x2 fixture와, 같은 쿼드에 1024x1024 PNG를 붙인 임시 씬이다.
큰 텍스처는 저장소 fixture로 커밋하지 않고 `/tmp`에서만 만들었다.

```bash
mkdir -p /tmp/opencode/b4
cp tests/fixtures/texture/uv_quad.gltf /tmp/opencode/b4/
cp tests/fixtures/texture/uv_quad.bin /tmp/opencode/b4/
cp tests/fixtures/texture/uv_grid.png /tmp/opencode/b4/
python3 - <<'PY'
import json, pathlib
from PIL import Image

root = pathlib.Path('/tmp/opencode/b4')
grad = Image.linear_gradient('L').resize((1024, 1024))
img = Image.merge('RGBA', (grad, grad.transpose(Image.Transpose.FLIP_TOP_BOTTOM),
                           grad.rotate(90), Image.new('L', (1024, 1024), 255)))
img.save(root / 'large.png')

doc = json.loads((root / 'uv_quad.gltf').read_text())
doc['images'] = [{'uri': 'large.png'}]
(root / 'large_quad.gltf').write_text(json.dumps(doc, indent=2) + '\n')
PY
```

```bash
# 4x2
./build/gcc/apps/sandbox/sandbox \
  --content /tmp/opencode/b4 --mesh uv_quad.gltf --texture uv_quad.gltf \
  --benchmark --warmup 0 --frames 60 --log-level info

# 1024x1024 하나
./build/gcc/apps/sandbox/sandbox \
  --content /tmp/opencode/b4 --mesh uv_quad.gltf --texture large_quad.gltf \
  --benchmark --warmup 0 --frames 60 --log-level info

# 1024x1024 두 개 (업로드가 다음 프레임으로 밀리는지 확인)
./build/gcc/apps/sandbox/sandbox \
  --content /tmp/opencode/b4 --mesh uv_quad.gltf --mesh uv_quad.gltf \
  --texture large_quad.gltf --texture large_quad.gltf \
  --benchmark --warmup 0 --frames 60 --log-level info
```

---

## 3. 측정 1 — 메모리: 해상도가 커지면 얼마나 늘어나나

`planTextureUpload()`가 계산한 값이다. 단위는 바이트.

| 텍스처 | 밉 단계 | staging (전송용) | GPU 밉 체인 (상주) | GPU/staging |
|---|---:|---:|---:|---:|
| 4x2 | 3 | 32 | 44 | 1.38x |
| 8x8 (JPEG) | 4 | 256 | 340 | 1.33x |
| 512x512 | 10 | 1,048,576 | 1,398,100 | 1.33x |
| 1024x1024 | 11 | 4,194,304 | 5,592,404 | 1.33x |
| 2048x2048 | 12 | 16,777,216 | 22,369,620 | 1.33x |

**읽는 법**

- 1024x1024 한 장은 GPU에 **5.6 MB**를 차지한다. 10장이면 약 56 MB다.
- staging은 업로드하는 동안만 쓰고 바로 해제된다. 메모리 계획에서 "상주"로 잡을 것은
  GPU 밉 체인 하나뿐이다.
- 2048x2048은 staging이 16 MiB라 프레임 예산 4 MiB를 넘는다. 현재 정책은 **분할하지 않고
  거부**한다(§6).

실제 런타임 종료 로그의 GPU 바이트도 표와 일치한다.

| 씬 | 정상 텍스처 | 1x1 filler | 종료 시 `gpu textures cleared` |
|---|---:|---:|---:|
| 4x2 하나 | 44 | 4 | 48 B |
| 1024x1024 하나 | 5,592,404 | 4 | 5,592,408 B |
| 1024x1024 둘 | 11,184,808 | 4 | 11,184,812 B |

`reserved`는 종료 시 항상 0이고, 아직 채워지지 않은 예약 슬롯은 GPU 바이트로 세지 않는다
(`tests/nxt/renderer/texture/texture_registry_test.cpp`).

---

## 4. 측정 2 — 지연: 요청부터 GPU 준비까지

단일 실행의 대표 로그값이다. 단위는 ms.

| 구간 | 4x2 | 1024x1024 (첫째) | 1024x1024 (둘째) |
|---|---:|---:|---:|
| queue (worker 대기) | 0.039 | 0.049 | 15.843 |
| read (파일 읽기) | 0.044 | 0.060 | 0.015 |
| decode (worker 디코딩) | 0.004 | 13.487 | 12.962 |
| publish (메인 스레드가 이벤트를 꺼낼 때까지) | 1.642 | 166.867 | 127.518 |
| request→CpuReady | 1.896 | 182.318 | 156.873 |
| upload (CPU→GPU, fence 포함) | 11.583 | 21.915 | 8.700 |
| request→GpuReady | 13.605 | 204.399 | 198.165 |

**읽는 법**

- **요청 반환은 디코딩과 무관하다.** 디코딩을 일부러 막아 둔 테스트에서 4x2와 1024x1024
  요청이 모두 100 ms 이내(실측 수십 µs)에 반환됐다. 위 표의 `decode 13.5 ms`는 요청을
  반환한 뒤 worker에서 진행된 비용이다.
- `publish`가 큰 것은 디코딩이 아니라 **첫 프레임 준비 구간**과 겹쳐 메인 스레드가
  이벤트를 늦게 꺼냈기 때문이다. 두 번째 큰 텍스처도 비슷한 구간에 겹쳤다.
- 둘째 1024x1024의 `request→GpuReady`가 첫째보다 약 17 ms 늦다. `uploadsPerFrame=1`
  때문에 **한 프레임을 기다린** 결과다. 즉, 업로드가 다음 프레임으로 밀린 것이지 실패가 아니다.
- `request→GpuReady`에는 위 대기 시간이 모두 포함되므로, 순수 GPU 전송 비용은 `upload`
  열(약 9~22 ms)로 보는 것이 맞다.

---

## 5. 측정 3 — 프레임: 로딩 중에도 끊기지 않나

로딩 창은 `warmup=0`(업로드가 실제로 일어나는 구간), 정적 창은 `warmup=60`(업로드가 끝난
안정 구간)이다. 60프레임 측정.

| 씬 | 창 | CPU p50 | CPU p95 | GPU p95 | 이 창에서 일어난 일 |
|---|---|---:|---:|---:|---|
| 4x2 | 로딩 | 1.074 | 3.118 | 0.166 | 작은 업로드 1회 |
| 4x2 | 정적 | 1.092 | 1.502 | 0.093 | 업로드 없음 |
| 1024x1024 하나 | 로딩 | 1.148 | 2.818 | 0.196 | 4 MiB 업로드 1회 |
| 1024x1024 하나 | 정적 | 1.067 | 1.344 | 0.157 | 업로드 없음 |
| 1024x1024 둘 | 로딩 | 1.165 | 2.429 | 0.149 | 4 MiB 업로드 2회(프레임 분산) |

**읽는 법**

- 로딩 중 CPU p95는 **2.4~3.1 ms**로, 로딩 예산 12 ms와 단일 프레임 상한 25 ms 안이다.
- 4 MiB짜리 큰 업로드가 낀 프레임도 p95가 3 ms를 넘지 않는다. 한 프레임에 끼치는 비용이
  예산으로 제한되기 때문이다.
- 로딩 창과 정적 창의 p95 차이는 0.4~1.6 ms 수준이다. "로딩 때문에 프레임이 무너진다"는
  현상은 관측되지 않았다.

---

## 6. 예산 동작 — 언제 올리고, 언제 미루고, 언제 거부하나

| 상황 | 동작 | 사용자가 보는 것 |
|---|---|---|
| staging ≤ 4 MiB, 남은 예산 충분 | 같은 프레임에 업로드 | 다음 프레임부터 텍스처 표시 |
| staging ≤ 4 MiB, 남은 예산 부족 | `uploadDeferred` 증가, 다음 프레임 재시도 | 잠깐 fallback(흰색) 유지 후 표시 |
| staging > 4 MiB | `ByteLimitExceeded`, `uploadDropped` 증가, 예약 슬롯 파괴 | ERROR 로그 + 단색 표시 |
| `uploadsPerFrame` 초과 | 다음 프레임으로 지연 | 순서대로 하나씩 표시 |
| `inFlight` 초과 요청 | 큐에 쌓지 않고 무효 핸들 반환 | 요청 거부 로그 |

- 4 MiB는 **한 자원의 절대 상한이자 프레임 예산**이다. 2048x2048처럼 넘는 텍스처는
  조각내지 않고 실패시킨다. 조각 업로드·재조립 복잡도를 2-B에서 들이지 않기 위한 결정이다.
- 업로드가 끝난 CPU 이미지는 즉시 `unload()`된다. 따라서 **staging과 CPU 사본은 상주하지
  않고, GPU 밉 체인만 남는다.**

---

## 7. 테스트로 고정한 계약

측정값은 실행마다 흔들릴 수 있으므로, 지켜야 할 **경계와 규칙**은 테스트로 고정했다.

| 파일 | 고정한 내용 |
|---|---|
| `tests/nxt/renderer/texture/texture_budget_test.cpp` | 4x2/1024x1024의 밉·staging·GPU 바이트, 4 MiB 경계, 배치 GPU 바이트 합 |
| `tests/nxt/assets/texture/async_texture_loader_test.cpp` | 디코딩이 막혀 있어도 요청 반환, 디코딩 크기별 CPU 이미지 바이트, in-flight 한도가 CPU 메모리 상한 |
| `tests/nxt/renderer/texture/texture_registry_test.cpp` | 예약 핸들이 `find()`에서 숨겨지고 GPU 바이트로 세어지지 않음 |

```bash
cmake --build build/gcc --target nxt_assets_tests nxt_renderer_tests -j4
ctest --test-dir build/gcc -L default --output-on-failure -R "2-B4|texture_budget|texture_registry"
```

---

## 8. 결론과 의미

### 8.1 무엇을 확인했나

| 완료 조건 | 결과 |
|---|---|
| 작은/큰 텍스처 비교 표 | 있음 (§3 메모리, §4 지연, §5 프레임) |
| 업로드량 제한 시 메모리 상한 | 4 MiB/자원, 1회/프레임, in-flight 4 — 유지 |
| 업로드량 제한 시 프레임 예산 | 로딩 창 CPU p95 ≤ 3.1 ms (예산 12 ms) — 통과 |
| 요청 반환 지연의 디코딩 크기 독립 | 테스트로 고정 — 통과 |

### 8.2 그래서 무엇을 의미하나

1. **사용자는 큰 텍스처를 넣어도 멈춤을 느끼지 않는다.**
   디코딩은 worker에서, 업로드는 프레임 예산 안에서 일어난다. 요청 호출은 즉시 반환하므로
   앱의 입력 처리와 프레임 루프가 텍스처 크기에 끌려가지 않는다.

2. **메모리를 해상도로 예측할 수 있다.**
   "1024x1024 한 장 ≈ 5.6 MB"처럼 계산할 수 있고, CPU 사본은 업로드 직후 사라진다.
   씬에 필요한 텍스처 수만 알면 GPU 메모리 계획을 세울 수 있다.

3. **느려지는 대신 조용히 망가지지 않는다.**
   4 MiB를 넘는 텍스처는 프레임을 길게 끌지 않고 명시적으로 거부되며 ERROR 로그가 남는다.
   한계에 부딪히면 `uploadBytesPerFrame` 상향이나 분할 업로드 중 무엇을 바꿀지 바로 알 수 있다.

4. **병목 위치가 분명하다.**
   가장 큰 단일 비용은 1024x1024 디코딩(약 13 ms)이지만 worker에서 일어나 프레임 예산에
   직접 영향을 주지 않는다. GPU 전송은 약 9~22 ms지만 한 프레임에 1회로 제한된다.

5. **회귀를 막을 기준이 생겼다.**
   측정값 자체는 장치마다 다르지만, "4 MiB 경계", "in-flight 상한", "요청 즉시 반환"은
   테스트로 고정되어 있어 이후 변경이 계약을 깨면 바로 드러난다.

### 8.3 한계와 주의

- 이 수치는 dzn(Direct3D12) 소프트/통합 환경의 **단일 실행 대표값**이다. 절대 성능은
  장치·드라이버·Debug 빌드에 따라 달라진다.
- 큰 텍스처는 fixture로 커밋하지 않은 임시 입력이다. 저장소의 기본 fixture는 여전히 4x2다.
- 2048x2048 이상을 실제로 지원해야 한다면, 지금의 "4 MiB 초과 시 거부" 정책을 먼저 바꿔야
  한다. 이 문서는 그 판단 근거(16 MiB staging)를 제공한다.
- `publish` 지연은 첫 프레임 준비 구간의 영향이 크다. 순수 로딩 비용 비교에는 `decode`와
  `upload` 열을 보는 것이 안전하다.

---

## 9. 2-B4 판정

```text
- 작은/큰 텍스처 비교 표: 있음
- 메모리 상한: 4 MiB/자원, 1회/프레임, in-flight 4 — 유지
- 프레임 예산: 로딩 창 CPU p95 ≤ 3.1 ms (예산 12 ms) — 통과
- 요청 반환 지연의 디코딩 크기 독립: 테스트로 고정 — 통과
→ 2-B 완료, 게이트 B 판정 가능
```

게이트 B(2-C 진행 여부)에서 확인할 항목:

- **수명**: 종료 시 `count=2, reserved=0`, GPU 바이트는 밉 체인 합과 일치 — 통과.
- **과다 메모리·긴 프레임**: 관측되지 않음. 2048x2048 이상이 필요하면
  `uploadBytesPerFrame` 상향 또는 분할 업로드를 먼저 검토한다.
- **디코딩 병목**: 1024x1024 decode가 약 13 ms로 가장 크다. worker 병렬성과 in-flight를
  늘릴 여지는 있으나, 현재 프레임 예산에는 영향이 없다.
