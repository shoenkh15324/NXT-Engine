# Phase 2 기준선 — 로딩·전환 비용

> 측정일: 2026-12-09
>
> 이 문서는 [phase2.md](../roadmap/phase2.md) 2-D의 산출물이다. 로딩·전환 중
> 프레임 비용과 최대 생존 자원을 같은 빌드·환경에서 비교하고, 기존 10만 삼각형
> 모드의 회귀 기준을 남긴다. Phase 3·4가 같은 명령으로 다시 잴 수 있게 하는 것이
> 목적이다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 로딩이 프레임을 얼마나 흔드나? | 작은 fixture 5요청에서 p50 차이 **≤ 0.2ms**, p95는 최대 **+0.1ms** | 로딩은 몇 프레임 안에 끝나고, 작은 콘텐츠에서는 p50보다 p95에 드러난다 |
| 전환은 얼마나 비싼가? | p95 **2.29 → 2.64ms** (중앙값, +0.35ms) | 씬 해제·재요청·재업로드가 p95를 올린다 |
| 전환 뒤 메모리가 느나? | peak CPU **568B**, peak GPU **700B** 그대로 | 1회 전환에서 기준선 복귀, 누적 없음 |
| 로딩 worker를 늘리면 빠른가? | 1 → 4 worker에서 **개선 없음**, p50은 오히려 +0.24ms | fixture가 작아 dispatch 오버헤드가 지배. in-flight 한도는 4 |
| 메시를 늘리면? | 1 → 4메시: 업로드 **136B → 544B**, p50 +0.1ms | 업로드 바이트는 선형, 프레임 비용은 작음 |
| 10만 삼각형은 어디가 병목인가? | CPU p50 **10.7ms**, GPU p50 **4.0ms**, draws **65,025** | CPU(컬링·기록·제출) 바운드. GPU 최적화 전에 제출 비용을 봐야 한다 |
| 재현성 | 같은 설정 3회, p50 편차 **≤ 0.5ms** (10만 모드는 ≤ 0.8ms) | 같은 환경·빌드에서 비교 가능한 수준 |

핵심 한 줄: **"작은 Phase 2 콘텐츠는 CPU·제출 비용이 지배하고 GPU는 거의 논다.
전환은 p95를 0.3~0.6ms 올리지만 자원은 기준선으로 돌아온다. 10만 삼각형 모드는
여전히 CPU 바운드이므로, 4-조명·다중 패스는 GPU 시간과 제출 비용을 분리해 판정해야
한다."**

---

## 1. 측정 환경

| 항목 | 값 |
|---|---|
| 호스트 | Linux (Wayland, libdecor) |
| GPU | Microsoft Direct3D12 (Intel Arc Graphics, IntegratedGpu), Mesa dzn |
| 빌드 | GCC, C++20, RelWithDebInfo (`gcc-bench` 프리셋) |
| 검증 레이어 | OFF (성능 측정). 정확성은 2-C5 Debug 결과를 인용 |
| 해상도 / swapchain | 1280x720 / images=4 |
| present 요청 | immediate |
| 실제 present | **Fifo로 폴백** (드라이버가 immediate 미지원). 57~58fps 상한 |
| 워밍업 / 측정 | 60 / 300 프레임 (로딩 겹침 설정은 0 / 300) |
| 반복 | 설정마다 3회 |

> present가 Fifo로 폴백되어 **wall fps는 처리량 지표가 아니다.** 이 문서의 판정은
> `cpu p50/p95`, `gpu p50/p95`, 최대 메모리, 요청·업로드 수로 한다. fifo 상한
> 아래에서 프레임 시간이 예산 안인지만 본다.

---

## 2. 지표 정의

| 지표 | 정의 | 읽는 법 |
|---|---|---|
| `cpu p50/p95` | 프레임 시작 → submit까지의 CPU 시간 | 컬링·기록·제출 비용 |
| `gpu p50/p95` | timestamp query(없으면 fence wait 근사) | 그리기 비용 |
| `draws` | 마지막 측정 프레임의 draw call 수 | 제출 부하 |
| `peak cpu` | 실행 중 `meshCpuBytes + textureCpuBytes` 최댓값 | CPU 파싱 데이터 피크 |
| `peak gpu` | 실행 중 `gpuMeshBytes + gpuTextureBytes` 최댓값 | GPU 상주 피크 |
| `completed/failed` | 로딩 완료·실패 요청 수 | 실패가 0인지 |
| `uploads/bytes` | GPU 업로드 횟수·staging 바이트 | 업로드 예산 사용량 |
| `reservedTextures` | 아직 채워지지 않은 GPU 텍스처 예약 슬롯 | 로딩 중 예약 피크 |

`peak`는 워밍업까지 포함한 실행 전체의 최댓값이다. 로딩이 워밍업에서 끝나는
설정도 피크에는 잡힌다.

---

## 3. 측정 명령

```bash
cmake --preset gcc-bench
cmake --build build/gcc-bench --target sandbox -j6

BIN=build/gcc-bench/apps/sandbox/sandbox
COMMON="--log-level info --present immediate"

# (a) 정적 표시: 워밍업에서 로딩을 끝낸 데모 씬
$BIN --benchmark --frames 300 --warmup 60 $COMMON

# (b) 로딩 겹침: 워밍업 0으로 측정 구간에 로딩을 넣는다
$BIN --benchmark --frames 300 --warmup 0 $COMMON

# (c) 로딩 worker 4
$BIN --benchmark --frames 300 --warmup 0 --load-workers 4 $COMMON

# (d) 전환: 측정 30번째 프레임 뒤에 switchScene + 같은 씬 재요청
$BIN --benchmark --frames 300 --warmup 60 --transition-at 30 $COMMON

# (e) 단일 메시
$BIN --mesh texture/uv_quad.gltf --texture texture/uv_quad.gltf \
  --content tests/fixtures --benchmark --frames 300 --warmup 0 $COMMON

# (f) 4메시 (같은 경로를 네 번 요청)
$BIN --mesh texture/uv_quad.gltf --texture texture/uv_quad.gltf \
     --mesh texture/uv_quad.gltf --texture texture/uv_quad.gltf \
     --mesh texture/uv_quad.gltf --texture texture/uv_quad.gltf \
     --mesh texture/uv_quad.gltf --texture texture/uv_quad.gltf \
  --content tests/fixtures --benchmark --frames 300 --warmup 0 $COMMON

# (g) 기존 10만 삼각형 회귀
$BIN --objects 100000 --benchmark --frames 300 --warmup 60 $COMMON
```

`benchmark: settings` 줄에 `loadWorkers`, `transitionAt`, `content`, `build`가 남고,
결과 줄에 `assets`·`memory peak`가 함께 나온다.

---

## 4. 결과 (3회 중앙값, 괄호는 최소–최대)

| 설정 | cpu p50 (ms) | cpu p95 (ms) | gpu p50 (ms) | gpu p95 (ms) | draws | peak cpu/gpu | completed | uploads/bytes |
|---|---|---|---|---|---|---|---|---|
| (a) 정적 데모 | 1.425 (1.370–1.622) | 2.290 (1.943–2.318) | 0.095 | 0.181 | 3 | 568B / 700B | 5 | 5 / 600B |
| (b) 로딩 데모 | 1.463 (1.311–1.787) | 2.420 (1.940–2.452) | 0.115 | 0.166 | 3 | 568B / 700B | 5 | 5 / 600B |
| (c) 로딩 worker 4 | 1.706 (1.616–1.954) | 2.469 (2.424–2.653) | 0.133 | 0.164 | 3 | 568B / 700B | 5 | 5 / 600B |
| (d) 전환 1회 | 1.593 (1.565–1.732) | 2.644 (2.562–2.877) | 0.111 | 0.164 | 3 | 568B / 700B | 10 | 10 / 1200B |
| (e) 1메시 | 1.571 (1.415–1.624) | 2.519 (2.119–2.643) | 0.110 | 0.151 | 1 | 104B / 152B | 2 | 2 / 136B |
| (f) 4메시 | 1.678 (1.524–1.934) | 2.581 (2.492–2.728) | 0.116 | 0.159 | 2 | 512B / 596B | 8 | 8 / 544B |
| (g) 10만 삼각형 | 10.734 (10.025–10.802) | 13.943 (13.517–14.925) | 4.011 | 5.435 | 65,025 | 0B / 4B | 0 | 0 / 0B |

- 데모 씬은 메시 3 + 텍스처 2, 요청 5건이다. `peak gpu`의 700B는 1x1 흰색
  fallback(4B) + 실제 텍스처 2장이다. `memory peak textures=3`은 fallback을
  포함한 레지스트리 수다.
- `4메시`는 같은 경로를 네 번 요청한다. 앞의 두 메시만 화면 안에 있고 나머지는
  컬링 대상이라 `draws=2`다. 로딩 비용 비교에는 유효하다.
- 10만 삼각형 모드는 메시·텍스처를 쓰지 않으므로 `peak cpu=0B`, `gpu=4B`(흰색
  fallback)이다. `draws=65,025`는 화면에 남은 삼각형 수다.

---

## 5. 해석

### 5.1 작은 콘텐츠는 CPU·제출 비용이 지배한다

- 데모·메시 모드의 `cpu p50`은 1.3~1.9ms, `gpu p50`은 0.09~0.13ms다. GPU는 거의
  놀고, 프레임 예산은 CPU 쪽에서 쓰인다.
- `fps≈57`은 Fifo 60Hz 상한이다. 이 환경에서 fps를 올리는 최적화는 의미가 없고,
  프레임 시간과 p95 꼬리를 봐야 한다.

### 5.2 로딩은 p50보다 p95에 드러난다

- (a) 정적과 (b) 로딩의 p50 차이는 0.04ms로 측정 잡음 수준이다. p95는 2.29 →
  2.42ms로 조금 올랐다. 요청 5건이 모두 몇 프레임 안에 끝나 300프레임 표본에서
  차지하는 비중이 작기 때문이다.
- (e) 1메시와 (f) 4메시를 비교하면 업로드 바이트가 136B → 544B로 4배가 되고
  p50은 약 0.1ms 올랐다. fixture가 작아 **파싱·디코딩보다 요청·업로드 고정 비용**이
  크다. 더 큰 콘텐츠의 I/O·디코딩 병렬성은 이 표로 판정할 수 없다(§7).

### 5.3 전환은 p95를 올리지만 자원은 돌아온다

- (d) 전환은 (a)보다 p95가 2.29 → 2.64ms로 +0.35ms 올랐다. 씬 해제, 재요청,
  재업로드가 겹치는 프레임이 생긴다.
- `peak cpu 568B`, `peak gpu 700B`는 (a)와 같다. 전환 전후로 자원이 누적되지
  않았다. `completed=10`, `uploads=10`은 전환 전 5 + 전환 후 5와 일치한다.
- `reservedTextures=2`는 전환 중 새 씬이 예약한 슬롯과 이전 씬 슬롯이 겹치는
  순간의 피크다. 전환이 끝나면 0으로 돌아간다(2-C5).

### 5.4 로딩 worker 1 → 4는 이 콘텐츠에서 이득이 없다

- (b) 1 worker p50 1.463ms, (c) 4 worker p50 1.706ms로 오히려 조금 높다.
  요청이 5건뿐이고 파싱이 짧아 worker 분배·동기화 비용이 더 크다.
- in-flight 한도는 메시·텍스처 각 4다. 한 번에 8메시를 요청하면 5번째부터
  `loader busy`로 거부된다(측정 중 확인). 더 큰 콘텐츠를 재려면 요청을 프레임에
  나눠 넣어야 한다. 이번 측정에서는 다루지 않았다.

### 5.5 10만 삼각형은 CPU 바운드다

- `cpu p50 10.7ms`, `p95 13.9ms`, `gpu p50 4.0ms`, `p95 5.4ms`다. GPU보다 CPU가
  2.5배 이상 크고, `draws=65,025`가 제출 비용을 만든다.
- 60Hz 예산 16.7ms 안에는 들어오지만, 4-조명·다중 패스로 GPU 비용이 늘면 CPU
  제출 비용과 합쳐 예산을 넘을 수 있다. 배칭·인스턴싱은 GPU 최적화가 아니라
  **제출 비용을 줄이는 후보**로 먼저 검토해야 한다.

---

## 6. 게이트 판정

| 게이트 | 판정 | 근거 |
|---|---|---|
| A — 비동기 메시 로딩 | 통과 | 2-A7. 유효·손상 fixture가 식별 가능한 오류로 끝남 |
| B — 텍스처 메모리·업로드 | 통과 | [phase2-b4.md](phase2-b4.md). 해상도 비례 메모리, 4MiB 단일 상한 |
| C — 전환·종료 수명 | 통과 | [phase2-c5.md](phase2-c5.md). 100회 전환, 종료 3시점, VUID/ERROR 0 |
| 2-D — 로딩·전환 기준선 | 통과 | 이 문서. 정적/로딩/전환/worker/메시 수/10만 회귀 표 |

---

## 7. 한계

- **fixture가 작다.** 데모는 메시 3 + 텍스처 2, 최대 4메시다. 파일 읽기·파싱·
  디코딩의 병렬성과 큰 텍스처 비용은 이 표로 판정하지 않는다. 2-B4의 단일
  텍스처 측정과 함께 봐야 한다.
- **present가 Fifo로 폴백된다.** dzn이 immediate를 지원하지 않아 fps는 60Hz
  상한이다. 절대 fps가 아니라 프레임 시간으로 비교한다.
- **캐시 조건을 통제하지 않았다.** 같은 파일을 반복 실행해 페이지 캐시가 warm인
  상태다. cold I/O 비용은 별도 측정이 필요하다.
- **3회 반복이다.** 편차를 보여 주는 용도이지 통계적 유의성을 주장하지 않는다.
- **검증 레이어는 OFF다.** 성능 실행과 정확성 실행을 분리했다. 정확성은 2-C5의
  Debug VUID/ERROR 0 결과를 인용한다.
- dzn은 conformant 구현이 아니므로 절대 수치보다 같은 환경 안의 비교와 기준선
  복귀를 판정 대상으로 삼는다.

---

## 8. Phase 3·4 인계

1. **10만 삼각형 회귀 명령을 유지한다.**
   `sandbox --objects 100000 --benchmark --frames 300 --warmup 60 --log-level info --present immediate`
2. **4-조명·다중 패스는 GPU 시간과 CPU 제출 비용을 분리해 판정한다.** 현재
   기준선은 CPU p50 10.7ms / GPU p50 4.0ms다. GPU가 늘어도 CPU 제출이 그대로면
   합이 예산을 넘는다.
3. **배칭·인스턴싱은 제출 비용 후보로 먼저 본다.** draws 65,025를 줄이는 것이
   GPU 셰이더 최적화보다 이 기준선에서는 효과가 크다.
4. **큰 콘텐츠 로딩은 요청을 프레임에 나눠 넣는다.** in-flight 한도가 4라
   한 번에 8메시를 요청하면 거부된다. 스트리밍·압축 텍스처는 후속 Phase다.
5. **전환 p95 예산은 3ms 안팎으로 본다.** 이번 측정의 전환 p95는 2.56~2.88ms다.
   씬이 커지면 이 값부터 확인한다.

---

## 9. 재현 체크리스트

- [x] `gcc-bench`(RelWithDebInfo)로 샌드박스 빌드
- [x] 설정마다 3회, 같은 명령·같은 fixture
- [x] `benchmark: settings`에 worker·전환 시점·콘텐츠·빌드 기록
- [x] `benchmark: assets`에 완료·실패·stale·업로드 수·바이트 기록
- [x] `benchmark: memory peak`에 최대 CPU/GPU 바이트 기록
- [x] 10만 삼각형 모드 재측정
- [x] Debug 검증 결과는 2-C5 문서 인용
