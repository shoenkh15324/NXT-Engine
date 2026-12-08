# NXT Engine 용어 사전

초보자가 설계 문서와 코드를 읽을 때 만날 수 있는 주요 용어들을 모았습니다.

모르는 단어가 나오면 여기서 먼저 찾아 보세요. 알파벳 순이 아니라, **처음 만날 가능성이 높은 순서**로 정리했습니다.

---

## 엔진 전체 구조

### Engine (엔진)
NXT Engine의 중심 클래스입니다. 창(window), 디바이스, 렌더러, 월드, 프레임 루프 등을 모두 소유하고 조립합니다. 사용자가 가장 먼저 만들고, 가장 나중에 버립니다.

### World (월드)
게임 속에 있는 모든 객체(WorldObject)의 모음입니다. 변환 행렬, 색상, 메시·텍스처 핸들을 가지며, 각 프레임마다 렌더러에 전달되어 그려집니다.

### WorldObject (월드 객체)
월드에 들어 있는 하나의 객체입니다. 위치(변환 행렬), 색상, 그릴 메시(mesh) 핸들, base color 텍스처 핸들을 가집니다.

---

## 렌더링 파이프라인

### Renderer (렌더러)
월드에 있는 객체들을 실제로 화면에 그리는 역할을 합니다. 컬링(culling)과 그리기 명령 기록을 담당하고, 메시·텍스처 GPU 자원과 sampler·descriptor를 소유합니다.

### TrianglePass (삼각형 패스)
현재 엔진이 지원하는 유일한 렌더 패스입니다. 단위 삼각형과 업로드 메시를 그리고, 2-B3부터 base color 텍스처를 UV로 샘플링합니다.

### TextureRegistry (텍스처 레지스트리)
GPU에 올라간 텍스처(image, view, descriptor set)를 핸들과 함께 보관합니다. 비동기 로딩을 위해 `reserve()`로 핸들만 먼저 발급하고, 업로드가 끝나면 `fill()`로 채웁니다. WorldObject는 실제 image를 직접 가지지 않고 이 레지스트리의 `TextureHandle`만 들고 있습니다.

### TextureUploader (텍스처 업로더)
CPU 이미지를 staging을 거쳐 device-local image로 복사하고 mipmap을 생성합니다. 업로드가 끝나면 image view와 descriptor set을 만들어 텍스처를 샘플링 가능한 상태로 넘깁니다.

### Sampler (샘플러)
텍스처를 읽을 때 텍셀 사이를 어떻게 채우고, UV가 범위를 벗어날 때 어떻게 처리할지 정하는 객체입니다. 2-B는 모든 base color 텍스처가 Linear 필터·Repeat 주소 모드의 sampler 하나를 공유합니다.

### Descriptor Set (디스크립터 셋)
셰이더가 읽는 텍스처 같은 자원을 binding 번호로 묶은 것입니다. 2-B3은 set 0, binding 0에 base color 텍스처 하나를 넣고, 텍스처마다 set을 하나씩 만들어 업로드 직후 한 번만 기록합니다.

### Base Color Texture (베이스 컬러 텍스처)
재질의 기본 색을 담은 텍스처입니다. 2-B는 glTF의 `baseColorTexture` 하나만 지원하며, `TEXCOORD_0` UV로 샘플링해 `baseColorFactor`에 곱합니다.

### Binding Filler (바인딩 채움 텍스처)
텍스처가 없는 오브젝트도 같은 pipeline layout으로 그리기 위해 묶는 1x1 흰색 텍스처입니다. `useTexture = 0`으로 sampling을 생략하므로 실패 대체 텍스처가 아닙니다.

### MeshRegistry (메시 레지스트리)
GPU에 올라간 메시(정점·인덱스 버퍼)와 그 그리기 범위를 핸들과 함께 보관합니다. WorldObject는 실제 버퍼를 직접 가지지 않고, 이 레지스트리의 핸들만 들고 있습니다.

### MeshUploader (메시 업로더)
CPU에 있는 메시 데이터를 GPU로 복사하는 역할을 합니다. staging 영역을 거쳐 device-local 버퍼로 올리고, fence로 완료를 기다립니다.

### DrawList (드로잉 목록)
한 프레임에 그릴 객체들의 목록입니다. 컬링을 거쳐_visible_인 객체만 여기에 담기고, 렌더러가 이 목록을 순서대로 GPU에 제출합니다.

---

## 잡 시스템 (병렬 처리)

### Scheduler (스케줄러)
작업(Job)을 여러 worker 스레드에 나누어 주는 역할입니다. 라운드 로빈 방식으로 worker를 선택하고, 모든 작업이 끝날 때까지 기다릴 수 있습니다.

### Worker (워커)
실제로 작업을 수행하는 스레드입니다. 각자 전용 큐를 가지고, 스케줄러가 준 작업을 꺼내 실행합니다.

### Job (잡)
한 번의 작업 단위입니다. 함수(function)와 완료 카운터를 가집니다. worker가 이 함수를 실행하고, 완료 카운터를 감소시킵니다.

### JobCounter (잡 카운터)
몇 개의 작업이 아직 끝나지 않았는지 세는 장치입니다. 스케줄러가 `waitIdle()`로 모든 작업이 끝날 때까지 기다릴 때 사용합니다.

### parallelFor (병렬 for)
한 범위를 여러 청크로 나누어 worker들에게 병렬로 처리하게 하는 편의 함수입니다. 예: 10만 개의 객체를 4개 worker가 각각 2만 5천 개씩 컬링하는 식.

---

## 메시 로딩 (2-A ~)

### AssetManager (애셋 매니저)
CPU 메시·이미지 데이터를 요청·완료·실패 상태로 관리합니다. 각 요청은 핸들(handle)로 식별되며, 상태는 Queued → Loading → CpuReady 또는 Failed로 진행됩니다.

### AsyncAssetLoader (비동기 애셋 로더)
메시 파일 읽기·glTF 파싱과 텍스처 이미지 디코딩을 메인 스레드가 아닌 별도 worker 스레드에서 수행합니다. 메인 스레드는 프레임을 계속 그릴 수 있고, 작업이 끝나면 이벤트로 완료를 알립니다.

### MeshHandle (메시 핸들)
메시를 식별하는 번호입니다. 세대(generation) 정보를 포함해서, 이미 해제된 메시의 핸들을 실수로 사용해도 안전하게 거부할 수 있습니다.

### CpuMesh (CPU 메시)
파싱이 끝난 후 CPU 메모리에 있는 메시 데이터입니다. 정점, 인덱스, 경계 상자 등을 가집니다. GPU로 올리기 전의 중간 상태입니다.

### GpuMesh (GPU 메시)
GPU 메모리에 올라가서 실제로 그려질 수 있는 메시입니다. device-local 정점·인덱스 버퍼를 가집니다.

### glTF (지엘티에프)
3D 모델 파일 포맷입니다. JSON(.gltf) 또는 바이너리(.glb) 형태일 수 있습니다. NXT Engine은 위치와 UV0만 지원합니다.

### Staging (스테이징)
CPU 데이터 GPU 메모리로 복사할 때 거치는 중간 영역입니다. CPU가 쓰기 가능한 메모리에 데이터를 채우고, GPU가 읽을 수 있는 device-local 버퍼로 복사합니다.

---

## GPU 및 Vulkan 관련

### RHI (Rendering Hardware Interface)
Vulkan, DirectX 등 하위 그래픽스 API를 추상화한 인터페이스입니다. NXT Engine은 현재 Vulkan 백엔드만 지원합니다.

### Device (디바이스)
사용할 GPU를 나타내는 논리 장치입니다. 버퍼, 이미지, 파이프라인 등을 만들 때 필요합니다.

### Swapchain (스와프체인)
화면에 보여줄 이미지들을 관리합니다. 더블 버퍼링 또는 트리플 버퍼링을 제공합니다.

### Fence (펜스)
GPU 작업이 끝났는지 CPU가 확인하는 신호 장치입니다. "이 프레임의 GPU 작업이 끝났나?"를 묻는 데 사용합니다.

### Semaphore (세마포어)
GPU 큐 내에서 작업 순서를 조정하는 신호 장치입니다. "이미지 획득이 끝났으니 렌더링을 시작해도 돼"처럼 GPU 간 협조에 사용합니다.

### Command Buffer (명령 버퍼)
GPU가 실행할 명령들을 기록해 두는 버퍼입니다. 버퍼 binding, draw 호출 등을 여기다 기록한 뒤 제출합니다.

### Present (프리젠트)
GPU가 그린 결과를 화면에 표시하는 작업입니다.

---

## 성능 및 검증

### Culling (컬링)
화면에 보이지 않는 객체를 미리 걸러내는 작업입니다. 프러스텀(camera frustum)과 객체의 경계 상자를 비교해서, 보이는 것만 남깁니다.

### p50 / p95 (퍼센타일)
측정값을 정렬했을 때 50%(중앙값)와 95% 지점의 값입니다. 프레임 시간을 말할 때 p95가 중요합니다. "대부분의 프레임이 이 시간 안에 끝난다"는 뜻이기 때문입니다.

### TSan (ThreadSanitizer)
여러 스레드가 동시에 메모리에 접근할 때 발생하는 데이터 레이스(data race)를 찾아주는 도구입니다. GCC의 `-fsanitize=thread`로 활성화합니다.

### Validation Layer (검증 레이어)
Vulkan 사용이 올바른지 확인하는 디버깅 도구입니다. 잘못된 API 호출, 자원 누수 등을 경고로 알려줍니다.

### ADR (Architecture Decision Record)
"왜 이렇게 설계했는가"를 기록한 문서입니다. 대안은 무엇이 있었고, 왜 이 선택을 했는지, trade-off는 무엇인지 정리합니다.
