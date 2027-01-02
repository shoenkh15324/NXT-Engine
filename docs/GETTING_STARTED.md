# NXT Engine 시작하기

NXT Engine의 빌드, 실행, 개발을 위한 전체 설정 가이드입니다.

## 1. 사전 요구사항

### 1.1 필수 도구

| 도구 | 최소 버전 | Windows | Linux (Ubuntu/Debian) | macOS |
|------|-----------|---------|----------------------|-------|
| **CMake** | 3.25 | `winget install Kitware.CMake` | `sudo apt install cmake` | `brew install cmake` |
| **컴파일러** | GCC 13 / Clang 16 / MSVC 19.40 | VS 2022 17.8+ | `sudo apt install g++-13 clang-16` | Xcode 15+ |
| **Vulkan SDK** | 1.3 | [Lunarg 설치 프로그램](https://vulkan.lunarg.com/) | `sudo apt install vulkan-sdk` | `brew install vulkan-sdk` |
| **Ninja** | 1.11 | `winget install Ninja-build.Ninja` | `sudo apt install ninja-build` | `brew install ninja` |
| **Python** | 3.8 | VS에 포함 / `winget install Python.Python` | `sudo apt install python3` | `brew install python` |
| **Git** | 2.30 | `winget install Git.Git` | `sudo apt install git` | `brew install git` |

### 1.2 GPU 및 드라이버 요구사항

| 플랫폼 | 요구사항 |
|---------|----------|
| **Windows** | NVIDIA 550+ / AMD 24.3+ / Intel 31.0+ (Vulkan 1.3 지원) |
| **Linux** | Mesa 23.3+ (AMD/Intel), NVIDIA 550+ 전용 드라이버 |
| **WSL2** | Windows 11 22H2+, WSLg, Windows 호스트의 GPU 드라이버 |

### 1.3 설치 확인

```bash
# 모든 플랫폼 공통
cmake --version          # 3.25+
ninja --version          # 1.11+
python3 --version        # 3.8+
vulkaninfo --summary     # GPU + Vulkan 1.3 확인

# Linux 전용
g++ --version            # 13+
clang --version          # 16+

# Windows (PowerShell)
cl                       # MSVC 버전
```

## 2. 빠른 시작

### 2.1 저장소 복제

```bash
git clone https://github.com/your-org/NXT-Engine.git
cd NXT-Engine

# 크로스 플랫폼을 위해 라인 엔딩 설정 (중요)
git config core.autocrlf input
```

### 2.2 구성 및 빌드

#### 2.2.1 Linux / WSL2 (GCC)

```bash
# Debug + 테스트 (개발용)
cmake --preset gcc
cmake --build --preset gcc-debug

# Release + 테스트 (성능 측정용)
cmake --preset gcc-release
cmake --build --preset gcc-release
```

#### 2.2.2 Windows (MSVC)

```powershell
# Debug + 테스트
cmake --preset msvc
cmake --build --preset msvc-debug

# Release + 테스트
cmake --preset msvc
cmake --build --preset msvc-release
```

### 2.3 테스트 실행

```bash
# 빠른 테스트: 기능 테스트만 (~2초)
ctest --preset gcc -L default

# 전체 테스트: 100회 스트레스 테스트 포함 (~2분)
ctest --preset gcc

# ThreadSanitizer (Linux/WSL2만)
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress

# 개별 테스트 케이스 나열
ctest --preset gcc -N

# 이름으로 테스트 케이스 실행
ctest --preset gcc -R '^core::event_queue::EventQueue는 capacity를 보존'

# 모듈(소스 파일) 단위 테스트 실행
ctest --preset gcc -R '^core::mpsc_queue::'

# 스위트 단위 테스트 실행
ctest --preset gcc -R '^core::'
```

각 `doctest`의 `TEST_CASE`는 별도의 CTest 테스트로 등록됩니다.
이름 형식은 `<스위트>::<모듈>::<테스트 케이스>`이므로, 정규식으로 스위트와 소스 파일 그룹을 선택할 수 있습니다.

### 2.4 샌드박스 실행

인자 없이 실행하면 Phase 4 기본 데모 씬이 열립니다.
기본 데모는 콘텐츠 오브젝트 8개와 바닥면으로 구성되고, `multipass`, `shadow`, `lighting`, `instancing`, `ibl`, `skybox`(cubemap), `grid`가 기본으로 켜져 있습니다.

```bash
# 기본 3D 데모 씬 실행 (8개 콘텐츠 오브젝트 + 바닥면)
./build/gcc/apps/sandbox/sandbox --log-level info

# Phase 1 방식의 10만 삼각형 Clip 공간 회귀 벤치마크
./build/gcc/apps/sandbox/sandbox --scene objects --objects 100000 --culling on --workers 4 --present immediate --log-level info

# Phase 4 기본 기능을 끄고 비교하기
./build/gcc/apps/sandbox/sandbox --instancing off --log-level info
./build/gcc/apps/sandbox/sandbox --shadow off --log-level info
./build/gcc/apps/sandbox/sandbox --materials 8 --log-level info
```

Phase 4 기능을 포함한 전체 구조를 이해하려면 [NXT Engine 아키텍처](design/01-overview/architecture.md)를 먼저 보는 것을 추천합니다.

## 3. 빌드 프리셋 참고

| 프리셋 | 생성기 | 구성 | 테스트 | 샌디타이저 | 용도 |
|--------|--------|------|--------|-----------|------|
| `gcc` | Ninja | Debug | ✅ | ❌ | 일상 개발 |
| `gcc-release` | Ninja | RelWithDebInfo | ✅ | ❌ | 성능 테스트 |
| `gcc-asan` | Ninja | Debug | ✅ | ✅ (ASan/UBSan) | 메모리 오류·정의되지 않은 동작 탐지 |
| `gcc-tsan` | Ninja | Debug | ✅ | ✅ (TSan) | 데이터 레이스 탐지 |
| `gcc-bench` | Ninja | RelWithDebInfo | ❌ | ❌ | 벤치마크 |
| `msvc` | Ninja | Debug | ✅ | ❌ | Windows 개발 |
| `msvc-release` | Ninja | Release | ✅ | ❌ | Windows 성능 |
| `msvc-bench` | Ninja | RelWithDebInfo | ❌ | ❌ | Windows 벤치마크 |
| `mingw` | Ninja | Debug | ✅ | ❌ | MinGW 크로스 컴파일 |

### 3.1 수동 구성 (고급)

```bash
# 커스텀 빌드 디렉터리
cmake -B build/custom \
  -DCMAKE_BUILD_TYPE=Debug \
  -DNXT_BUILD_TESTS=ON \
  -DCMAKE_CXX_COMPILER=g++-13 \
  -GNinja

cmake --build build/custom
```

---

## 4. 샌드박스 옵션

```bash
./sandbox [options]

Options:
  --objects N           Clip 공간 단위 삼각형 오브젝트 수 (기본: 100000, 최소: 1, --scene objects)
  --instances N         --scene instances 월드에 배치할 인스턴스 수 (기본: 100000, 최소: 1, 4-D2)
  --materials N         기본 데모 재질 수 (미지정 시 기본 4개, 4-B4)
  --bindless on|off     bindless 배열 vs per-texture descriptor 경로 비교 (기본: on, 5-A4)
  --indirect on|off     간접 드로우 vs per-object draw 경로 비교 (기본: off, 5-B4)
  --gpu-cull on|off     GPU 프러스텀 컬링·간접 인수 compaction 경로 (기본: off, 5-C4~C6)
  --multi-indirect on|off 다중 간접 draw 구간·오브젝트 레코드 경로 (기본: off, 5-C5)
  --indirect-verify on|off GPU 간접 결과를 CPU 경로와 동기 검증 (기본: off, 5-C4~C6)
  --async-compute on|off 전용 compute 큐 업로드/비동기 compute 경로 비교 (기본: off, 5-C1/C2)
  --transfer-queue on|off 전용 transfer 큐 업로드 경로 비교 (기본: off, 5-C1/C2)
  --compute on|off      입자·볼륨 갱신 compute 패스와 그래픽스 소비 패스 (기본: on, 6-A)
  --particles N         시뮬레이션할 입자 수 (기본: 1024, 최소: 1, 6-A4)
  --volumetric on|off   정적 볼륨 레이 마칭 패스 (기본: on, 6-B2)
  --ray-march-steps N   픽셀당 레이 마칭 스텝 수 (기본: 64, 8..512, 6-B2)
  --volume-size N       볼륨 텍스처 한 변 복셀 수 (기본: 32, 8..128, 6-B4)
  --tf PRESET           볼륨 전송 함수 프리셋 texel|blue-red|blackbody|grayscale|bone|soft-tissue|air (기본: blue-red, 6-B3·6-C3)
  --tf-upload-bytes N   프레임당 TF LUT 업로드 예산 바이트 (기본: 4096, 최소 16, 6-C3)
  --data on|off         과학 데이터셋 비동기 로딩 (기본: off, 6-C1)
  --data-path PATH      로딩할 데이터셋 파일 경로 (--data on과 함께 필요, 6-C1)
  --data-param KEY=VALUE 중립 데이터·시각화 파라미터 적용 (반복 가능, 6-C5)
  --ui on|off           ImGui UI 어댑터와 UI 패스 (기본: off, 7-A0)
  --ui-font PATH        UI 한글 폰트(.ttf/.otf) 경로 (--ui on 필요, 7-A0)
  --culling on|off      프러스텀 컬링 (기본: on)
  --workers N           프레임 worker 스레드 수, 0 = 자동 (기본: 0)
  --load-workers N      로딩 worker 스레드 수 (기본: 1)
  --present MODE        fifo | mailbox | immediate (기본: fifo)
  --log-level LEVEL     trace | debug | info | warn | error | fatal
  --profiler on|off     CPU 스코프 프로파일링 활성화 (기본: on)
  --benchmark           고정 프레임 실행 후 리포트 1회 출력 후 종료
  --frames N            벤치마크 측정 프레임 수 (기본: 600)
  --warmup N            측정 전 버릴 프레임 수 (기본: 60)
  --content DIR         glTF·이미지 경로 기준 디렉터리 (기본: content)
  --mesh PATH           그릴 glTF 경로 (반복 가능, content 기준)
  --texture PATH        --mesh와 같은 인덱스에 붙일 base color glTF 경로 (반복 가능)
  --scene KIND          demo | mesh | objects | shadow-fixture | instances (월드 종류 명시, 실제 선택과 일치해야 함)
  --camera-eye X Y Z    절대 카메라 위치 (기본: 0 0 4, eye 미지정 시 시작 자세는 기준면 위 y=2, 4-A5)
  --camera-target X Y Z 바라보는 점 (기본: 0 0 0)
  --camera-up X Y Z     위쪽 벡터 (기본: 0 1 0)
  --camera-speed X      이동 속도, 월드 단위/초 (기본: 3)
  --camera-sensitivity X 마우스 회전 감도, 라디안/논리 픽셀 (기본: 0.003)
  --camera-motion KIND  benchmark 측정 프레임마다 카메라 동작 주입: none | move | rotate | zoom
  --fov X               세로 시야각, 도 (기본: 60)
  --near X              가까운 평면 거리 (기본: 0.1)
  --far X               먼 평면 거리 (기본: 100)
  --view 2d|3d          정사영(2d) / 원근(3d) 투영 (기본: 3d)
  --upload-bytes N      프레임당 GPU 업로드 예산 바이트, 0 = 기본 16MiB
  --multipass on|off    transient offscreen 경유 다중 패스 (기본: on, 4-A4; dzn은 issues/0002 참고)
  --skybox MODE         배경 하늘: procedural | cubemap | off (기본: cubemap, 5-D1)
  --ibl on|off          정적 환경 맵 기반 IBL (기본: on, 5-D1)
  --ibl-irradiance-size N  irradiance cubemap 한 면 해상도 (기본: 32, 5-D5)
  --ibl-prefilter-size N   pre-filtered cubemap 밉 0 해상도 (기본: 128, 5-D5)
  --ibl-prefilter-mips N   pre-filtered cubemap 밉 단계 수 (기본: 5, 5-D5)
  --ibl-brdf-size N      BRDF LUT 한 변 해상도 (기본: 512, 5-D5)
  --postprocess on|off  HDR bloom·tonemap 후처리 (기본: on, 5-D4)
  --exposure X          후처리 tonemap 노출값 (기본: 1.0, 5-D4)
  --grid on|off         기준면 그리드 표시 (기본: on, 4-A5)
  --env PRESET          환경 프리셋 dark|neutral|scientific (기본: dark, 4-A5)
  --grid-scale X        그리드 minor 칸 크기, 미터 (기본: 1, 4-A5)
  --lighting on|off     방향광·Lambert/GGX 셰이딩 (기본: on, 4-B3)
  --shadow on|off       방향광 그림자 깊이 패스 (기본: on, --objects Clip 월드는 자동 off)
  --shadow-size N       그림자 맵 크기: 1024 | 2048 | 4096 (기본: 2048)
  --shadow-pcf on|off   3×3 PCF 필터 (기본: on)
  --instancing on|off   배치 기반 인스턴싱 draw 경로 (기본: on, 4-D3)
  --report-json PATH    벤치마크 전체 결과 JSON (--benchmark 필요)
  --feature-report PATH 장치 기능 판정 JSON을 쓰고 종료 (5-A0)
  --capture-frame N     캡처할 제시 프레임 번호
  --capture PATH        캡처 PPM 출력 경로
  --capture-json PATH   캡처 정보 JSON 출력 경로
  --frame-hash          캡처 프레임 해시만 출력
  --stress              전환·종료·300프레임 수명 stress 실행 (--data on --data-path로 데이터셋 포함 가능)
  --transitions N       전환 stress 횟수 (기본: 100, --stress 필요)
```

`--data on`과 `--data-path PATH`는 반드시 함께 써야 합니다. `--data off`여도 `--data-path`만
주면 거부되며, `--feature-report`와는 함께 쓸 수 없습니다. `--stress`는 `--data on --data-path PATH`와
함께 써서 frame-lifetime 구간에 데이터셋 로딩·300프레임 수명 검증을 포함할 수 있습니다. 데이터셋 형식·오류 코드·
fixture 해시는 [assets/dataset-contract.md](assets/dataset-contract.md)에 정리되어 있습니다.

7-A0의 UI는 `--ui on`으로 켭니다. 기본값이 `off`인 이유는 기존 3D 렌더 기준선과 화면 해시를 그대로 보존하기 위해서입니다.
`--ui on`을 주면 Dear ImGui 백엔드가 왼쪽 위에 작은 진단 창을 그리고, `--ui-font PATH`로 한글 폰트를 지정할 수 있습니다.
이 창은 7-A0 계약 검증용 최소 UI이며, 실제 Editor 셸·패널·Inspector는 7-A2 이후에 추가됩니다.
UI를 빌드에서 빼려면 CMake 옵션 `-DNXT_USE_UI=OFF`를 사용합니다.

`--data-param KEY=VALUE`는 6-C5의 중립 데이터·시각화 파라미터 계약을 CLI에서 직접 검증·적용합니다.
예를 들어 `--data-param nxt.volume.rayMarchSteps=128`은 `--ray-march-steps 128`과 같은 validator·상태 경로를
쓰고, `nxt.tf.preset`, `nxt.tf.colormap`, `nxt.volume.resolution`, `nxt.volume.densityScale`,
`nxt.volume.clipping.enabled`, `nxt.data.normalization.min` 같은 키를 쓸 수 있습니다. 키·타입·범위·기본값·
적용 분류 표는 [assets/dataset-contract.md](assets/dataset-contract.md) §11에 있습니다.

`--feature-report PATH`는 디바이스 기능 판정(`DeviceFeatures`)을 JSON으로 남기고
장면·프레임 루프를 실행하지 않고 종료합니다. 시작 로그의 `device features:` 줄,
`--report-json`의 `device` 객체·`deviceFeatures` 문자열과 같은 값을 씁니다.

`--frames`와 `--warmup`은 `--benchmark`와 함께 쓸 때만 유효합니다.
`--present`의 기본값은 `fifo`입니다.
`immediate`를 요청해도 드라이버가 지원하지 않으면 엔진이 `fifo`로 폴백하며, WSLg dzn에서는 실제로 이 폴백이 일어납니다.
따라서 WSL에서 60fps 근처로 보이는 것은 엔진의 프레임 제한이 아니라 VSync(FIFO) 폴백 때문입니다.

### 4.1 Phase 4 기능 빠른 둘러보기

Phase 4의 전체 설명은 [NXT Engine 아키텍처](design/01-overview/architecture.md)의 Phase 4 렌더링 아키텍처에 있고, 아래 명령으로 기능별 차이를 직접 확인할 수 있습니다.

```bash
# 기본 데모: multipass, shadow, lighting, instancing 모두 켜짐
./build/gcc/apps/sandbox/sandbox --log-level info

# 그림자 켜기/끄기
./build/gcc/apps/sandbox/sandbox --shadow off --log-level info
./build/gcc/apps/sandbox/sandbox --shadow on --log-level info

# 인스턴싱 끄기/켜기
./build/gcc/apps/sandbox/sandbox --instancing off --log-level info
./build/gcc/apps/sandbox/sandbox --instancing on --log-level info

# 재질 1개와 8개 비교
./build/gcc/apps/sandbox/sandbox --scene demo --materials 1 --log-level info
./build/gcc/apps/sandbox/sandbox --scene demo --materials 8 --log-level info

# 그림자 bias/PCF 품질 확인용 절차적 fixture
./build/gcc/apps/sandbox/sandbox --scene shadow-fixture --shadow on --log-level info

# 10만 인스턴스 벤치마크 (아래 리포트 표본과 같은 그림자 off 조건)
./build/gcc/apps/sandbox/sandbox --benchmark --scene instances --instances 100000 --instancing on --shadow off --report-json /tmp/instances.json --log-level info

# 전환·종료·300프레임 수명 stress
./build/gcc/apps/sandbox/sandbox --stress --transitions 100 --log-level info
# GPU cull·다중 간접·compute 큐까지 포함한 수명 stress
./build/gcc/apps/sandbox/sandbox --stress --transitions 100 \
  --gpu-cull on --multi-indirect on --async-compute on --log-level info
```

### 4.2 프리셋 예시

```bash
# 기본 3D 데모 실행
./build/gcc/apps/sandbox/sandbox --log-level info

# Phase 1 10만 삼각형 Clip 공간 회귀 확인
./sandbox --scene objects --objects 1000 --log-level warn
./sandbox --scene objects --objects 100000 --culling on --workers 4 --present immediate --log-level info

# 벤치마크 모드: 고정 프레임, 리포트 1회, 자동 종료
./sandbox --benchmark --scene objects --objects 100000 --frames 1200 --warmup 120 --present immediate

# Phase 4: World 공간 동일 메시 10만 인스턴스 벤치마크
./sandbox --benchmark --scene instances --instances 100000 --report-json instances.json --log-level info

# Phase 4: 300프레임 수명 stress
./sandbox --stress --transitions 100 --log-level info
```

### 4.3 텍스처 예시 (2-B3)

```bash
# 저장소 fixture로 PNG base color 텍스처 표시
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture \
  --mesh uv_quad.gltf --texture uv_quad.gltf \
  --log-level info

# 서로 다른 텍스처 두 개 (PNG + JPEG), 자동 종료
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture \
  --mesh uv_quad.gltf --mesh uv_quad.gltf \
  --texture uv_quad.gltf --texture uv_quad_jpeg.gltf \
  --benchmark --warmup 120 --frames 60 --log-level info

# 텍스처 없는 오브젝트의 단색 fallback
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture --mesh uv_quad.gltf \
  --benchmark --warmup 120 --frames 60 --log-level info
```

Debug 빌드는 검증 레이어를 자동으로 켭니다.
`gpu texture ready ... set=0x...`가 텍스처마다 서로 다른 값으로 나오고 `Validation Error`가 없으면 정상입니다.
`--texture`는 `--mesh`와 같은 인덱스로 짝지어지며, `--mesh`보다 개수가 적으면 남는 메시는 `baseColorFactor` 단색으로 그립니다.

### 4.4 카메라 입력 예시 (3-A5)

```bash
# 기본 데모에서 C로 커서 캡처, WASD 이동, Space/Shift 상승·하강, 마우스 회전, 휠 줌
./build/gcc/apps/sandbox/sandbox --camera-speed 3 --camera-sensitivity 0.003

# 이동 속도와 마우스 감도 조절
./build/gcc/apps/sandbox/sandbox --camera-speed 5 --camera-sensitivity 0.005
```

> `--objects` 월드는 Phase 1 clip 공간 회귀 월드라 카메라 이동이 화면에 반영되지 않습니다.
> 카메라 입력 확인은 인자 없는 기본 데모나 `--mesh`를 쓰세요.
> `WASD`로 이동하고 `Space`로 상승, `Shift`로 하강합니다.
> `C`로 커서를 캡처/해제하고, `Esc`로 즉시 해제합니다.
> 캡처 중이 아닐 때는 마우스 회전이 적용되지 않습니다.
> 환경 단축키는 카메라 입력과 분리돼 있습니다 (4-A5): `1` 그리드 토글, `2` skybox 모드 순환
> (IBL on이면 procedural→cubemap→off, off이면 procedural↔off),
> `3` 프리셋 순환(dark→neutral→scientific), `4` 볼륨 전송 함수 순환(texel→blue-red→blackbody→grayscale→bone→soft-tissue→air, 6-B3·6-C3),
> `Home` 전체 프레이밍, `R` 시작 자세와 속도 배율 1.0 복귀.

### 4.5 출력 이해하기

```
benchmark: result status=ok frames=10 warmup=5 wall=0.165s fps=60.4 fps*=165.0 throughput=0.06M/s draws=1 batches=1 instancesPerDraw=1e+03 profiler=on graphPasses=5 barriers=10 transientBytes=3686400 materialBinds=1 descriptorUpdates=17 pipelines=8 pipelineCreates=0 shadowResolution=2048 shadowBytes=33554432 instanceUploadBytes=79680 instanceBuffers=16 instanceBufferBytes=343040 instanceAllocations=20
benchmark: cpu p50=6.061 p95=7.003ms gpu p50=2.004 p95=2.781ms shadowGpu p50=0.257 p95=0.906ms fence p50=0.295 p95=0.391ms
benchmark: segments record p50=4.789 p95=5.496ms camera p50=0.006 p95=0.008ms cull p50=1.071 p95=1.242ms batch p50=0.095 p95=0.124ms graph p50=0.060 p95=0.070ms submit p50=0.090 p95=0.120ms
```

| 필드 | 의미 |
|------|------|
| `cpu p50/p95` | CPU 프레임 시간 (중앙값 / 95백분위수) |
| `gpu p50/p95` | GPU 프레임 시간 (타임스탬프 쿼리 기준) |
| `fence p50/p95` | CPU가 GPU를 기다린 시간 |
| `draws` | 이번 프레임에 기록한 씬 draw 수 |
| `batches` | 배치 수. 인스턴싱이 켜져 있으면 `draws`와 같아야 함 |
| `instancesPerDraw` | 배치당 인스턴스 수의 중앙값 |
| `graphPasses` / `barriers` | 렌더 그래프의 패스 수와 배리어 수 |
| `materialBinds` | base color descriptor set을 bind한 횟수 |
| `descriptorUpdates` | descriptor를 기록한 누적 수. 프레임 중에는 늘어나지 않아야 함 |
| `pipelines` / `pipelineCreates` | 씬 파이프라인 수와 프레임 중 생성 수. 생성 수는 0이어야 함 |
| `shadowResolution` / `shadowBytes` | 그림자 맵 해상도와 메모리 |
| `instanceUploadBytes` / `instanceBuffers` / `instanceBufferBytes` / `instanceAllocations` | 인스턴스 업로드와 슬롯 버퍼 통계 |
| `transientBytes` | transient 자원 풀의 캐시 바이트 |
| `record` | 명령 기록 총 시간 |
| `cull` | 병렬 컬링 시간 |
| `batch` | 배치 목록을 만드는 시간 |
| `graph` | 렌더 그래프를 만들고 컴파일하는 시간 |
| `submit` | Vulkan 제출 시간 |

### 4.6 벤치마크 리포트

`--benchmark`는 중간 요약 대신 마지막에 `benchmark:` 리포트를 한 번 남기고 스스로 종료합니다.
`--report-json PATH`를 함께 주면 같은 값을 JSON 파일로도 저장합니다.
아래 출력은 10만 인스턴스 + `--shadow off` 기준 예시입니다. 그림자를 켜면 `graphPasses`와 `shadow*` 값이 달라집니다.

```
[INFO][Engine] benchmark: settings scene=instances objects=0 instances=100000 meshes=1 materials=0 content=content frames=60 warmup=30 workers=22 ... present=immediate build=RelWithDebInfo
[INFO][Engine][FrameLoop] benchmark: result status=ok frames=60 warmup=30 wall=1.216s fps=49.3 fps*=125.5 throughput=6.21M/s draws=1 batches=1 instancesPerDraw=9.9e+04 profiler=on graphPasses=4 barriers=8 transientBytes=3686400 materialBinds=1 descriptorUpdates=17 pipelines=8 pipelineCreates=0 shadowResolution=0 shadowBytes=0 instanceUploadBytes=7912800 instanceBuffers=16 instanceBufferBytes=41958400 instanceAllocations=20
[INFO][Engine][FrameLoop] benchmark: cpu p50=7.965 p95=10.088ms gpu p50=8.632 p95=11.528ms shadowGpu n/a fence p50=0.159 p95=0.235ms
[INFO][Engine][FrameLoop] benchmark: segments record p50=7.082 p95=8.774ms cull p50=1.360 p95=1.900ms batch p50=4.148 p95=4.700ms graph p50=0.020 p95=0.026ms submit p50=0.037 p95=0.056ms
```

`wall`은 워밍업을 뺀 측정 구간이고, `fps`는 그 구간의 실제 프레임률입니다.
`fps*`는 `1000 / cpu p50` 상한입니다.
WSLg dzn은 `present=immediate`를 요청해도 FIFO로 폴백되므로 `fps`는 참고값으로 보고, `cpu record`, `gpu frame`, `p50/p95`를 중심으로 비교합니다.
Phase 4 측정 결과는 [phase4-baseline.md](benchmarks/phase4/phase4-baseline.md)와 [phase4-maintenance.md](benchmarks/phase4/phase4-maintenance.md)에 있습니다.

---

## 5. ASan/UBSan으로 실행하기 (Linux/WSL2)

```bash
cmake --preset gcc-asan
cmake --build build/gcc-asan -j 8

ctest --preset gcc-asan -L default --output-on-failure
ctest --preset gcc-asan -L stress --output-on-failure
```

Phase 4 유지보수 게이트 기준으로 `default` 563개와 `stress` 45개 테스트가 모두 통과했습니다.

## 6. ThreadSanitizer로 실행하기 (Linux/WSL2)

TSan은 데이터 레이스를 탐지합니다.
WSL2에서는 ASLR을 비활성화해야 합니다.

### 6.1 래퍼 스크립트 사용 (권장)

```bash
# TSan 빌드 구성
cmake --preset gcc-tsan
cmake --build --preset gcc-tsan

# ASLR 비활성화 후 스트레스 테스트 실행
./tools/linux/tsan_test_runner.sh ctest --preset gcc-tsan -L stress
```

### 6.2 수동 실행

```bash
# 현재 세션에서 ASLR 끄기
setarch "$(uname -m)" -R bash

# 테스트 실행
ctest --preset gcc-tsan -L stress
```

### 6.3 기대 결과

- **모든 테스트 통과** — `nxt::` 코드에 데이터 레이스 없음
- **TSan 리포트 0건** — Phase 4 유지보수 게이트 기준 `stress` 45개 테스트 통과
- **타임아웃** — `core_stress/*` 180초, `renderer_stress/*` 120초, `engine_stress/*` 180초

## 7. 컴파일러 캐시 (선택 사항)

ccache/sccache는 컴파일 결과를 캐시해 재빌드 속도를 높입니다.
CMake 모듈이 자동으로 감지하므로 별도 설정 없이 설치만 하면 동작합니다.

### 7.1 설치

```bash
# Ubuntu / WSL2
sudo apt install ccache

# Windows (MSVC) — sccache 권장
winget install Mozilla.sccache

# macOS
brew install ccache
```

### 7.2 동작 방식

- `NXT_USE_COMPILER_CACHE=ON`(기본값)이면 configure 시 PATH에서 `ccache`/`sccache`를 찾음
- 이미 `CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER`가 설정돼 있으면(예: `CMakeUserPresets.json`) 그 값 존중
- 찾지 못하면 메시지만 출력하고 **캐시 없이 빌드** (실패하지 않음)
- MSVC + 캐시 조합이면 `/Z7`(Embedded PDB)로 자동 전환해 PDB 충돌 방지

### 7.3 끄기 / 강제 지정

```bash
# 캐시 비활성화
cmake --preset gcc -DNXT_USE_COMPILER_CACHE=OFF

# 특정 프로그램 강제 지정
cmake --preset gcc -DNXT_COMPILER_CACHE_PROGRAM=/usr/bin/ccache
```

---

## 8. 머신별 오버라이드 (CMakeUserPresets.json)

공유 프리셋(`CMakePresets.json`)에는 플랫폼·머신 종속 값이 없습니다.
각 PC에서 `CMakeUserPresets.json`을 만들어 다음을 지정합니다.

- 컴파일러 캐시 경로 고정
- 빌드 병렬도(`jobs`)
- 툴체인 파일, 추가 캐시 변수

> `.gitignore`에 포함돼 있습니다.

### 8.1 예시: Linux 12코어 + ccache 고정

`CMakeUserPresets.json`:

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "gcc-local",
      "inherits": "gcc",
      "cacheVariables": {
        "NXT_COMPILER_CACHE_PROGRAM": "/usr/bin/ccache"
      }
    }
  ],
  "buildPresets": [
    {
      "name": "gcc-debug-local",
      "inherits": "gcc-debug",
      "jobs": 8
    }
  ]
}
```

사용법:

```bash
# 공유 프리셋 상속 + 로컬 값 적용
cmake --preset gcc-local
cmake --build --preset gcc-debug-local
```

### 8.2 예시: Windows MSVC + sccache 고정

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "msvc-local",
      "inherits": "msvc",
      "cacheVariables": {
        "NXT_COMPILER_CACHE_PROGRAM": "C:/Users/you/sccache.exe"
      }
    }
  ],
  "buildPresets": [
    {
      "name": "msvc-debug-local",
      "inherits": "msvc-debug",
      "jobs": 8
    }
  ]
}
```

## 9. IDE 설정

### 9.1 VS Code (권장)

**확장 프로그램:**

- `ms-vscode.cpptools` (C/C++ IntelliSense)
- `ms-vscode.cmake-tools` (CMake 연동)
- `llvm-vs-code-extensions.vscode-clangd` (Clangd LSP)
- `bierner.markdown-mermaid` (README의 Mermaid 다이어그램)

**설정 (`.vscode/settings.json`):**

`.vscode/`는 머신 로컬(git 무시 대상이므로), 각 머신에서 아래 두 `cmake.ctest.*` 줄이 필요합니다.
`testSuiteDelimiter`가 없으면 CMake Tools가 모든 CTest 항목을 평평한 목록으로 보여줍니다(모든 OS 공통).

```json
{
  "cmake.useCMakePresets": "always",
  "cmake.ctest.testSuiteDelimiter": "::",
  "cmake.ctest.testSuiteDelimiterMaxOccurrence": 0,
  "clangd.arguments": ["--compile-commands-dir=${workspaceFolder}/build/msvc"]
}
```

GCC 프리셋(Linux/WSL)에는 `build/gcc`를 `build/msvc` 대신 사용합니다.
delimiter는 정규 표현식이며, `::`는 이스케이프 불필요하지만 `.`는 `\\.`로 이스케이프 필요합니다.

`cmake.ctest.testSuiteDelimiter`는 VS Code Testing 뷰가 CTest 이름을 `::`로 그룹화하게 합니다.
따라서 `core::mpsc_queue::MpscQueue는 ...` 같은 이름이 `core` → `mpsc_queue` → 테스트 케이스 트리로 보입니다.

테스트 이름은 `tests/nxt/cmake/DiscoverTestsBySource.cmake`에서 생성됩니다.
Windows에서는 디스커버리 단계가 테스트 실행 파일의 UTF-8 출력을 파일(`OUTPUT_FILE` + `file(READ ... ENCODING UTF-8)`)로 읽어야 하며, `OUTPUT_VARIABLE`로 읽으면 시스템 코드 페이지(CP949)로 디코딩돼 한글 테스트 이름이 깨집니다.

**작업 (`.vscode/tasks.json`):**

```json
{
  "version": "2.0.0",
  "tasks": [
    {
      "label": "Build Debug",
      "type": "shell",
      "command": "cmake --build --preset gcc-debug",
      "group": { "kind": "build", "isDefault": true },
      "problemMatcher": ["$gcc"]
    },
    {
      "label": "Test Default",
      "type": "shell",
      "command": "ctest --preset gcc -L default --output-on-failure",
      "group": "test"
    }
  ]
}
```

### 9.2 CLion

1. **File → Open** → `CMakeLists.txt` 선택
2. **Toolchains**: GCC 13 / Clang 16 / MSVC
3. **CMake Profiles**: `CMakePresets.json`에서 `gcc`, `gcc-release`, `gcc-tsan` 추가
4. **Run Configurations**: `ctest` with `--preset gcc -L default`

### 9.3 Visual Studio 2022

1. **Open → CMake** → 폴더 선택
2. **CMake Settings**: `CMakePresets.json` 자동 감지
3. **Select Target**: `sandbox` 또는 `nxt_core_tests`
4. **Debug → Start** (F5)

## 10. 프로젝트 구조

```
NXT-Engine/
├── apps/sandbox/           # 데모 애플리케이션
├── content/                # 앱 데모용 메시·텍스처 (CC0)
├── docs/
│   ├── assets/             # glTF·재질·텍스처 계약 문서
│   ├── benchmarks/         # 성능 데이터
│   ├── design/             # 아키텍처 시퀀스
│   ├── roadmap/            # 단계별 계획
│   └── issues/             # 플랫폼 우회 방법
├── shaders/                # GLSL 소스
│   ├── scene/              # 씬 셰이더 + pertexture/ 변형
│   ├── environment/        # sky·cubemap sky·grid
│   ├── shadow/             # 깊이 전용 그림자 패스
│   ├── compute/            # 간접 compact/cull·후처리 gain
│   ├── ibl/                # GPU IBL 생성 셰이더
│   └── postprocess/        # HDR bloom·tonemap 셰이더
├── src/nxt/
│   ├── core/               # 진단, 메모리, 잡, 시간
│   ├── math/               # 선형 대수, 기하
│   ├── platform/           # 윈도우 추상화
│   ├── graphics/           # RHI + Vulkan 백엔드
│   ├── renderer/           # 씬, 컬링, 패스, 카메라 (camera/compute/descriptor/frame/graph/ibl/indirect/mesh/passes/scene/shadow/texture/upload/world)
│   ├── engine/             # 엔진 조립, 프레임 루프·기능·벤치마크·씬 (frame/features/benchmark/scene)
│   └── assets/             # 리소스 로딩 (loading·glTF·이미지·텍스처)
├── tests/
│   ├── nxt/                # 단위 + 스트레스 테스트 (src/nxt 미러링)
│   └── fixtures/           # glTF·텍스처 테스트 데이터 (테스트·스트레스용)
├── tools/
│   ├── linux/              # tsan_test_runner.sh
│   └── win32/              # measure-baseline.ps1, measure-benchmark.ps1
├── CMakeLists.txt
├── CMakePresets.json
├── GETTING_STARTED.md
└── README.md
```

## 11. 자주 발생하는 문제

### 11.1 TSan: "unexpected memory mapping"

**원인:** WSL2 ASLR이 TSan의 예약 메모리 영역과 충돌.

**해결:** `./tools/linux/tsan_test_runner.sh` 또는 `setarch "$(uname -m)" -R` 사용.

### 11.2 Vulkan: "No suitable GPU found"

Vulkan 1.3을 지원하는 호환 GPU나 드라이버가 없는 상태입니다.

**해결:**

- Windows: GPU 드라이버 업데이트
- Linux: `sudo apt install mesa-vulkan-drivers` (AMD/Intel) 또는 NVIDIA 전용 드라이버
- WSL2: Windows 호스트에 Vulkan 드라이버 설치, WSLg 활성화 확인

### 11.3 빌드: "CMAKE_CXX_COMPILER not found"

**원인:** 컴파일러가 PATH에 없거나 잘못된 프리셋 사용.

**해결:**

```bash
# Linux: g++-13 설치
sudo apt install g++-13

# 명시적 컴파일러 지정
cmake -B build -DCMAKE_CXX_COMPILER=g++-13 -GNinja
```

### 11.4 테스트 행 / 타임아웃

**원인:** `scheduler.stop()` 이후 잡 제출, 또는 `JobCounter` 조기 소멸.

**디버깅:**

```bash
# 단일 테스트 상세 출력으로 실행
ctest --preset gcc -R '^core::scheduler::Scheduler' -V

# 또는 바이너리 직접 실행
./build/gcc/tests/nxt/core/nxt_core_tests --test-case="Scheduler*" --log-level trace

# waitIdle() 누락 확인
grep -rn "scheduler.stop()" src/
```

### 11.5 링크 에러: "undefined reference to doctest::..."

**원인:** 테스트 타겟에 `main.cpp`가 없음 (`DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN` 포함 필요).

**해결:** 테스트 CMakeLists에 `main.cpp` 포함:

```cmake
add_executable(nxt_core_stress_tests
    main.cpp          # ← 필수
    job_stress_test.cpp
)
```

## 12. 다음 단계

1. **전체 구조와 Phase 4 렌더링 아키텍처** → [design/01-overview/architecture.md](design/01-overview/architecture.md)
2. **컴포넌트 설계** → [design/02-components/renderer.md](design/02-components/renderer.md)
3. **로드맵 읽기** → [roadmap/phase4.md](roadmap/phase4.md)
4. **Phase 4 기준선 실행** → [benchmarks/phase4/phase4-baseline.md](benchmarks/phase4/phase4-baseline.md)
5. **기여하기** → README의 [CONTRIBUTING](../README.md#contributing) 참고

## 13. 지원

- **이슈**: GitHub Issues (버그/기능 요청)
- **토론**: GitHub Discussions (질문)
- **문서**: `/docs` 폴더의 설계 문서

_마지막 업데이트: 2026-12-30_
