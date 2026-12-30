# NXT Engine 용어 사전

초보자가 설계 문서와 코드를 읽을 때 만나는 주요 용어를 모았습니다.
모르는 단어가 나오면 여기서 먼저 찾아보세요.
설명은 Phase 5까지 반영한 현재 구현을 기준으로 합니다.

---

## 엔진 전체 구조

### Engine (엔진)
NXT Engine의 중심 클래스입니다.
창, 디바이스, 스왑체인, 렌더러, 프레임 루프, 에셋 로더, 스케줄러를 소유하고 조립합니다.
앱은 `Engine::create()`로 엔진을 만들고 `run()` 또는 `runBenchmark()`로 실행합니다.

### FrameLoop (프레임 루프)
한 프레임의 제출과 표시를 담당합니다.
프레임 레인마다 커맨드 버퍼, fence, acquire semaphore를 두고, swapchain 이미지마다 present semaphore를 둡니다.
`frame()`은 이전 제출의 fence를 기다린 뒤 acquire, record, submit, present 순서로 한 프레임을 진행합니다.

### FrameContext (프레임 컨텍스트)
한 프레임 동안만 사는 렌더링 입력 묶음입니다.
색·깊이 부착물, 화면 크기, 프레임 레인 번호, view·projection 행렬, 환경 설정, 이번 프레임 DrawList, BatchList, 조명 값이 들어 있습니다.

### Scene (논리 씬)
에셋 로더와 앱이 관리하는 논리 오브젝트 목록입니다.
GPU 핸들을 직접 보관하지 않고, 씬 전환·언로드 때 정리할 소유 자산을 추적합니다.

### SceneObject (씬 오브젝트)
논리 씬에 들어 있는 오브젝트입니다.
로컬 변환, 색, 메시·텍스처·재질 핸들, 공간 정보를 가집니다.

### SceneProxy (씬 프록시)
렌더러가 실제로 그리는 오브젝트 스냅샷입니다.
모델 행렬, 월드 경계 상자, base color, 텍스처·메시 핸들, metallic·roughness, 공간, 그림자 캐스터 여부를 가집니다.
`WorldObject`는 예전 이름이고 지금은 `SceneProxy`의 별칭입니다.

### World (월드)
`SceneProxy` 목록을 draw 순서대로 보관하는 렌더링 월드입니다.
Engine이 소유하고, 컬링과 draw가 이 목록을 사용합니다.

---

## 렌더링 기본 용어

### Renderer (렌더러)
월드 오브젝트를 GPU로 그리는 역할을 합니다.
컬링, 배칭, 인스턴스 업로드, 렌더 그래프 구성, 패스 기록, 메시·텍스처 레지스트리와 descriptor 소유를 맡습니다.

### 패스 (Pass)
한 번에 하는 그리기 단계입니다.
이 엔진에는 `ShadowPass`, `EnvironmentPass`의 sky와 grid, `ScenePass`, `CopyPass`가 있습니다.

### RenderGraph (렌더 그래프)
패스가 읽고 쓰는 자원을 선언하면 실행 순서와 이미지 배리어를 정해 주는 장치입니다.
패스 사이의 의존성을 위상 정렬하고, 같은 의존성이면 선언 순서를 유지합니다.
순환 의존성, 생산자 없는 읽기, 중복 쓰기는 명시적인 오류로 거부합니다.

### 자원 (Resource)
패스가 읽거나 쓰는 이미지나 버퍼입니다.
swapchain 색 이미지, 깊이 이미지, 그림자 맵, transient 중간 색 이미지가 대표적입니다.

### Persistent 자원
여러 프레임 동안 살아 있는 자원입니다.
swapchain 이미지, 깊이 이미지, 그림자 맵, 업로드된 메시·텍스처가 여기에 해당합니다.
렌더 그래프에는 `importResource`로 가져옵니다.

### Transient 자원
한 프레임 안에서만 필요한 임시 자원입니다.
멀티패스의 중간 색 이미지가 대표적이고, 렌더 그래프가 `createResource`로 만들며 `TransientPool`이 실제 이미지를 관리합니다.

### TransientPool (임시 자원 풀)
형식·크기·밉 수·용도가 같은 transient 이미지를 재사용하는 풀입니다.
프레임이 끝나면 이미지를 파괴하지 않고 풀에 돌려주므로, 300프레임을 돌려도 메모리가 늘어나지 않습니다.

### 배리어 (Barrier)
GPU가 이미지의 용도를 바꾸기 전에 이전 작업과 다음 작업의 순서를 맞추는 명령입니다.
렌더 그래프는 패스의 읽기·쓰기 usage를 보고 필요한 배리어를 자동으로 계획합니다.

### Pipeline (파이프라인)
셰이더, 정점 입력 배치, 깊이 테스트, 블렌딩 같은 그리기 상태를 하나로 묶은 규칙입니다.
같은 상태의 draw는 같은 파이프라인을 공유합니다.

### 셰이더 계약 (Shader Contract)
셰이더가 기대하는 정점 입력 location, push constant 크기, uniform·texture의 set과 binding을 렌더러가 시작 시 검사하는 규칙입니다.
SPIR-V를 직접 읽어 확인하고, 맞지 않으면 파이프라인을 만들기 전에 명확히 실패합니다.

### Descriptor Set (디스크립터 셋)
셰이더가 텍스처나 uniform buffer를 찾을 수 있도록 binding 번호로 묶어 둔 주소록입니다.
현재 씬 셰이더는 set 0을 프레임 공통 uniform, set 1을 base color 텍스처·재질, set 2를 그림자 파라미터와 그림자 맵, set 3을 후처리 gain, set 4를 다중 간접 오브젝트 레코드, set 5를 IBL 환경 샘플러로 씁니다.

### Descriptor Set Layout (디스크립터 셋 레이아웃)
descriptor set의 binding 번호, type, shader stage를 정한 양식입니다.
파이프라인 layout이 이 양식을 참조하므로, descriptor set layout은 파이프라인보다 오래 살아야 합니다.

### Descriptor Pool (디스크립터 풀)
descriptor set을 발급하고 회수하는 풀입니다.
텍스처를 해제할 때 descriptor set을 pool로 돌려준 뒤 image view와 image를 해방합니다.

### Uniform (유니폼)
모든 draw가 공유하는 값을 shader에 넘기는 방법입니다.
이 엔진은 set 0에 프레임 공통 uniform을 두고, 카메라 행렬과 조명 값을 담습니다.

### Push Constant (푸시 상수)
draw 직전에 shader로 바로 보내는 작은 값 묶음입니다.
오브젝트 변환, 색, metallic, roughness, 공간 플래그를 넘기는 데 씁니다.

### Material (재질)
표면이 빛을 어떻게 반사하는지 나타내는 데이터입니다.
baseColorFactor, base color texture, metallic, roughness를 가집니다.

### Base Color Texture (베이스 컬러 텍스처)
재질의 기본 색을 담은 텍스처입니다.
glTF의 `baseColorTexture`를 `TEXCOORD_0` UV로 샘플링해 base color factor에 곱합니다.

### Binding Filler (바인딩 채움 텍스처)
텍스처가 없는 오브젝트도 같은 파이프라인 layout으로 그리기 위해 묶는 1x1 흰색 텍스처입니다.
`useTexture = 0`으로 sampling을 생략하므로 실패 대체 텍스처가 아닙니다.

### Lambert 확산
표면이 빛을 받는 각도에 따라 밝아지는 단순한 확산 반사 모델입니다.
metallic이 1에 가까우면 확산 반사가 줄어듭니다.

### GGX
거친 표면의 반사광을 계산하는 모델입니다.
roughness가 작으면 반사광이 좁고 날카롭고, 크면 넓고 부드럽게 퍼집니다.

### IBL (Image-Based Lighting)
정적 환경 큐브맵의 irradiance로 확산 환경광을, pre-filtered cubemap과 BRDF LUT로 시점 의존 반사를 계산하는 조명입니다.
카메라가 움직여도 큐브맵을 다시 굽지 않고 매 프레임 시점 벡터로 반사 방향을 계산합니다.
이미지와 descriptor는 `IBLProbe`가 소유하며, 첫 프레임 그래프의 GPU compute 패스가 한 번 생성합니다 (5-D1~D3).

### Bindless / Material Set (5-A)
bindless 경로는 텍스처·재질을 고정 크기 descriptor 배열에 두고 인덱스로 접근하는 방식입니다.
`BindlessHeap`은 인덱스를 결정적으로 할당·해제하고, `BindlessMaterialSet`은 set 1의 texture/material 배열과 프레임 레인별 재질 UBO를 소유합니다.
장치가 `descriptorIndexing`을 지원하지 않거나 `--bindless off`이면 per-texture descriptor set 경로로 내려갑니다.

### 간접 드로우 / GPU 컬링 / 다중 간접 (5-B~C)
간접 드로우는 draw 인수를 버퍼에 담아 `drawIndirect`/`drawIndexedIndirect`로 제출하는 방식입니다.
`--gpu-cull`은 compute 셰이더가 프러스텀 컬링과 compaction을 수행해 간접 인수를 GPU에서 작성하고, `--multi-indirect`는 같은 상태의 오브젝트를 구간으로 묶어 `drawIndirectCount`로 제출합니다.
`--indirect-verify`는 GPU 결과를 CPU 경로와 동기 비교하는 검증 모드이며, 기본값은 모두 `off`입니다.

### HDR 후처리 (5-D4)
`PostProcessPass`가 transient `hdrScene`에서 bright 영역을 추출·blur하고 ACES tonemap으로 swapchain에 출력하는 경로입니다.
후처리 off이면 기존 LDR offscreen + `CopyPass` 또는 직접 그리기 경로를 사용합니다.

### Shadow Map (그림자 맵)
빛 위치에서 장면을 한 번 그려서 각 픽셀의 가장 가까운 깊이를 저장한 이미지입니다.
본 패스는 현재 픽셀의 빛 공간 깊이와 비교해 그림자를 판정합니다.

### Shadow Bias (그림자 바이어스)
그림자 비교 전에 깊이를 살짝 밀어 주는 값입니다.
자기 그림자가 자기 표면에 얼룩처럼 생기는 acne를 줄입니다.

### PCF (Percentage Closer Filtering)
그림자 경계를 부드럽게 만들기 위해 주변 텍셀을 여러 번 샘플링해 평균 내는 방법입니다.

### Caster (캐스터)
그림자 맵에 깊이를 기록하는 오브젝트입니다.
`SceneProxy::castsShadow`가 false인 오브젝트는 캐스터에서 제외하고 그림자 맵 경계 계산에서도 뺍니다.

### 멀티패스 (Multipass)
씬을 swapchain에 바로 그리지 않고 transient offscreen 이미지에 먼저 그린 뒤 복사 패스로 swapchain에 옮기는 경로입니다.
렌더 그래프가 여러 패스를 연결하는지 확인하는 기준 경로입니다.

### Offscreen
화면에 바로 보이지 않는 중간 이미지에 그리는 것입니다.
이 엔진에서는 transient 색 이미지가 offscreen으로 쓰이고, CopyPass가 swapchain으로 복사합니다.

### Batch (배치)
메시, 재질, 파이프라인 상태, 공간이 같은 오브젝트 묶음입니다.
이 엔진은 배치 하나를 draw 하나로 그립니다.

### BatchKey (배치 키)
배치를 구분하는 기준입니다.
메시 핸들, base color 텍스처 핸들, metallic, roughness, 공간, 파이프라인 종류가 들어가고 색은 들어가지 않습니다.

### InstanceData (인스턴스 데이터)
인스턴스 하나가 GPU로 넘기는 데이터입니다.
80바이트이고, 변환 행렬 `Mat4`(64바이트)와 색 `Vec4`(16바이트)로 이루어집니다.

### BatchList (배치 목록)
visible 오브젝트를 배치로 묶고 배치별 인스턴스 배열을 연속으로 저장하는 목록입니다.
배치 순서는 첫 등장 순서이고, 배치 안 인스턴스 순서는 월드 순서입니다.

### InstanceUploader (인스턴스 업로더)
프레임 슬롯별 persistent mapped 버퍼에 인스턴스 데이터를 복사하는 객체입니다.
프레임마다 새 버퍼를 만들지 않고, capacity가 부족할 때만 버퍼를 다시 만듭니다.

### 인스턴싱 (Instancing)
같은 메시를 여러 위치에 그릴 때 메시는 한 번만 두고 위치·색만 인스턴스별 데이터로 바꿔 한 번의 draw로 여러 개를 그리는 방법입니다.
현재 엔진은 per-instance vertex attribute를 사용합니다.

### Vertex Attribute (정점 속성)
정점 버퍼나 인스턴스 버퍼에서 shader 입력으로 들어가는 값입니다.
location 번호, binding 번호, offset, format을 가집니다.

### Vertex Input Rate (정점 입력 보폭)
vertex attribute가 정점마다 다음으로 넘어가는지, 인스턴스마다 다음으로 넘어가는지 정합니다.
`Vertex`는 정점 단위, `Instance`는 인스턴스 단위입니다.

### Present / FIFO / Immediate
`Present`는 GPU가 그린 결과를 화면에 내보내는 일입니다.
`FIFO`는 VSync처럼 디스플레이 주사율에 맞춰 제한하고, `Immediate`는 가능한 한 바로 내보내 VSync 제한을 피합니다.
드라이버가 `Immediate`를 지원하지 않으면 엔진은 경고를 남기고 `FIFO`로 폴백합니다.

---

## 카메라와 기하

### Camera (카메라)
eye(위치), target(바라보는 점), up(위쪽 방향), FOV, aspect, near, far를 값으로 가집니다.
`view()`로 뷰 행렬을, `projection()`으로 원근 또는 정사영 투영 행렬을 만듭니다.

### CameraController (카메라 컨트롤러)
`WASD`, `Space`, `Shift`, 마우스 회전·팬, 휠 돌리·속도 조절을 카메라 이동으로 바꿉니다.
pitch는 ±89도로 제한하고 roll은 고정합니다.

### View 행렬 / Projection 행렬
뷰 행렬은 월드 좌표를 카메라 기준 좌표로 바꾸고, 투영 행렬은 카메라 좌표를 클립 공간으로 바꿉니다.
최종 화면 변환은 보통 projection × view × model 순서로 계산합니다.

### Frustum (프러스텀)
카메라가 볼 수 있는 절단된 피라미드 영역입니다.
컬링에서 화면 밖 오브젝트를 버릴 때 경계 상자와 비교합니다.

### AABB (축 정렬 경계 상자)
축에 평행한 상자입니다.
오브젝트가 차지하는 대략의 부피를 나타내며 컬링과 피킹 판정에 씁니다.

### Culling (컬링)
화면에 보이지 않는 오브젝트를 미리 걸러내는 작업입니다.
병렬 컬링은 청크 순서대로 결과를 합쳐 월드 순서를 보존합니다.

### DrawList (드로잉 목록)
한 프레임에 그릴 객체들의 목록입니다.
컬링을 거쳐 visible인 SceneProxy만 담기고, 렌더러가 이 목록을 배치하거나 순서대로 그립니다.

---

## 에셋과 업로드

### AssetManager (애셋 매니저)
CPU 메시·이미지 데이터를 요청·완료·실패 상태로 관리합니다.
각 요청은 핸들로 식별되고 Queued → Loading → CpuReady 또는 Failed로 진행됩니다.

### AsyncAssetLoader (비동기 애셋 로더)
메시 파일 읽기·glTF 파싱과 텍스처 이미지 디코딩을 별도 worker 스레드에서 수행합니다.
메인 스레드는 프레임을 계속 그리면서 완료 이벤트를 받습니다.

### MeshHandle / TextureHandle / MaterialHandle
메시, 텍스처, 재질을 식별하는 핸들입니다.
세대(generation) 정보를 포함해서 해제된 핸들을 실수로 사용하면 안전하게 거부됩니다.

### CpuMesh / GpuMesh
CpuMesh는 파싱이 끝난 CPU 메모리 메시이고, GpuMesh는 GPU 버퍼에 올라간 메시입니다.

### MeshRegistry / MeshUploader
`MeshRegistry`는 GPU 메시와 핸들을 보관하고, `MeshUploader`는 CPU 메시를 staging을 거쳐 device-local 버퍼로 올립니다.

### TextureRegistry / TextureUploader
`TextureRegistry`는 GPU 텍스처와 descriptor set을 보관하고, `TextureUploader`는 CPU 이미지를 staging과 blit으로 올려 view와 descriptor set을 만듭니다.

### Sampler (샘플러)
텍스처를 읽을 때 텍셀 사이를 어떻게 채우고 UV가 범위를 벗어나면 어떻게 처리할지 정하는 객체입니다.
base color 텍스처는 Linear 필터와 Repeat 주소 모드를 쓰는 공유 sampler 하나를 사용합니다.

### Staging (스테이징)
CPU 데이터를 GPU 메모리로 복사할 때 거치는 중간 영역입니다.
CPU가 쓰기 가능한 메모리에 데이터를 채우고, GPU가 읽을 수 있는 device-local 버퍼나 이미지로 복사합니다.

---

## 잡 시스템

### Scheduler (스케줄러)
작업을 여러 worker 스레드에 나누어 주고, `waitIdle()`로 모든 작업이 끝날 때까지 기다릴 수 있습니다.

### Worker (워커)
실제로 작업을 수행하는 스레드입니다.
각자 전용 큐를 가지고 스케줄러가 준 작업을 실행합니다.

### Job / JobCounter
Job은 한 번의 작업 단위이고, JobCounter는 남은 작업 수를 세어 완료를 기다리는 장치입니다.

### parallelFor
한 범위를 여러 청크로 나누어 worker가 병렬로 처리하게 하는 편의 함수입니다.
병렬 컬링이 이 경로를 사용합니다.

---

## GPU와 Vulkan

### RHI (Rendering Hardware Interface)
Vulkan 같은 하위 그래픽스 API를 추상화한 계층입니다.
Engine과 Renderer는 `vk::` 타입을 직접 쓰지 않고 RHI 핸들과 함수만 사용합니다.

### Device (디바이스)
사용할 GPU를 나타내는 논리 장치입니다.
버퍼, 이미지, 파이프라인, descriptor를 만들 때 필요합니다.

### Swapchain (스왑체인)
화면에 보여줄 이미지들을 관리합니다.
엔진은 기본적으로 세 장 이상의 이미지를 두고, acquire한 이미지에 그려 present합니다.

### Fence (펜스)
GPU 작업이 끝났는지 CPU가 확인하는 동기화 객체입니다.
프레임 레인마다 하나씩 두고, 같은 레인을 다시 쓰기 전에 이전 제출이 끝났는지 기다립니다.

### Semaphore (세마포어)
GPU 큐 작업 사이의 순서를 맞추는 동기화 객체입니다.
acquire한 이미지가 사용 가능해지면 렌더 제출을 시작하고, 렌더 제출이 끝나면 present를 시작합니다.

### Command Buffer / CommandEncoder
Command Buffer는 GPU 명령을 기록하는 버퍼이고, CommandEncoder는 엔진이 명령을 기록할 때 거치는 RHI 창구입니다.

### Queue / QueueRole (5-C1)
RHI는 그래픽스·compute·transfer 큐를 `QueueRole`로 구분합니다.
전용 queue family가 있으면 compute·transfer 제출을 분리하고, 없으면 그래픽스 큐로 폴백합니다.

### Validation Layer (검증 레이어)
Vulkan 사용이 올바른지 확인하는 디버깅 도구입니다.
잘못된 API 호출, 잘못된 layout, 자원 누수 등을 로그로 알려줍니다.

### Device Lost / OOM
GPU 장치가 제거되거나 메모리 할당이 실패한 상태입니다.
현재 정책은 fail-fast이고, 프레임 제출·업로드를 중단한 뒤 프로세스를 종료하는 것입니다.
정상 종료 순서와 자원 정리 규칙은 [rhi.md](02-components/rhi.md) §7에 있습니다.

---

## 성능과 검증

### p50 / p95
측정값을 정렬했을 때 50%(중앙값)와 95% 지점의 값입니다.
프레임 시간에서 p95는 "대부분의 프레임이 이 시간 안에 끝난다"는 뜻으로 봅니다.

### TSan (ThreadSanitizer)
여러 스레드가 동시에 같은 메모리를 접근할 때 생기는 데이터 레이스를 찾아주는 도구입니다.
GCC의 `-fsanitize=thread`로 켭니다.

### ASan / UBSan
잘못된 메모리 접근과 정의되지 않은 동작을 찾아주는 도구입니다.
GCC의 `-fsanitize=address,undefined`로 켭니다.

### 수명 stress (Lifetime Stress)
여러 프레임을 반복한 뒤 transient, descriptor, pipeline, 그림자, 인스턴스 자원 수와 바이트가 기준 상태로 돌아왔는지 확인하는 테스트입니다.

### 부채 등록부 (Debt Register)
지금 바로 고치지 않고 남겨 둔 문제와 분리·해결 계획을 적어 두는 목록입니다.
Phase 4 부채는 [phase4-maintenance.md](../benchmarks/phase4/phase4-maintenance.md) §6에, Phase 5 부채는 [phase5-d6.md](../benchmarks/phase5/phase5-d6.md) §6에 있습니다.

### 기준선 (Baseline)
같은 조건에서 다시 측정해 비교하기 위한 성능·메모리 기준값입니다.
Phase 4 기준선은 [phase4-baseline.md](../benchmarks/phase4/phase4-baseline.md)에 있고, Phase 5 측정은 [phase5-d5.md](../benchmarks/phase5/phase5-d5.md)·[phase5-d6.md](../benchmarks/phase5/phase5-d6.md)에 있습니다.
