# Renderer 컴포넌트 설계

Renderer는 월드에 있는 객체들을 실제로 GPU로 그리는 역할을 합니다.

먼저 용어부터 잡고 갑시다.
**렌더 패스(render pass)** 는 '한 번에 그리는 단계'입니다.
이 엔진에는 지금 패스가 하나(`ScenePass`)뿐이고, 그 패스가 월드의 오브젝트를 색상·깊이 이미지에 그립니다.
**파이프라인(pipeline)** 은 그 패스가 어떤 셰이더와 상태로 그릴지를 묶은 규칙 묶음이고, **descriptor** 는 셰이더가 읽을 텍스처를 번호로 연결하는 주소록입니다.
자세한 뜻은 [용어 사전](../00-glossary.md)을 참고하세요.

이 문서는 Renderer, MeshRegistry, MeshUploader, TextureRegistry, TextureUploader, ScenePass가 어떤 책임을 가지는지 설명합니다.

---

## 1. Renderer의 책임

Renderer는 다음과 같은 일을 합니다.

| 책임 | 설명 |
|---|---|
| **컬링 (Culling)** | 화면에 보이지 않는 객체를 걸러냄 (병렬 처리 가능) |
| **그리기 명령 기록** | CommandEncoder에 draw 호출 등을 기록 |
| **메시 GPU 등록** | MeshRegistry에 GPU 메시 등록, 핸들 반환 |
| **메시 GPU 해제** | MeshRegistry에서 메시 제거, GPU 버퍼 파괴 |
| **텍스처 GPU 등록** | TextureRegistry에 GPU 텍스처 등록, 핸들 반환 |
| **텍스처 GPU 해제** | TextureRegistry에서 텍스처 제거, image·view·descriptor set 파괴 |
| **Sampler·descriptor 소유** | base color sampler, set layout, pool을 Renderer가 소유 |
| **씬 패스 기록** | ScenePass에 FrameContext와 부착물 기술자를 넘겨 그리기 명령을 기록 |

---

## 2. 핵심 클래스

### Renderer
- `src/nxt/renderer/renderer.hpp`, `renderer.cpp`
- 컬링과 그리기 명령 기록을 총괄합니다.
- `MeshRegistry`를 소유해서 GPU 메시의 수명도 함께 관리합니다.

### MeshRegistry (메시 레지스트리)
- `src/nxt/renderer/mesh/mesh_registry.hpp`, `mesh_registry.cpp`
- GPU에 올라간 메시(정점·인덱스 버퍼)와 그 그리기 범위를 핸들과 함께 보관합니다.
- WorldObject는 실제 버퍼를 직접 가지지 않고, 이 레지스트리의 핸들만 들고 있습니다.
- 2-A7에서 `count/gpuBytes` 보유량 카운터를 추가해서, 종료 시 모든 GPU 자원이 해제되었는지 assert로 검증합니다.

### MeshUploader (메시 업로더)
- `src/nxt/renderer/mesh/mesh_upload.hpp`, `mesh_upload.cpp`
- CPU 메모리에 있는 메시 데이터를 GPU로 복사합니다.
- staging 영역에 데이터를 채우고, device-local 버퍼로 복사하며, fence로 완료를 기다립니다.
- 업로드 후 staging, command buffer, fence를 모두 파괴합니다.

### ScenePass (씬 패스)
- `src/nxt/renderer/passes/scene_pass.hpp`, `scene_pass.cpp`
- 현재 엔진이 지원하는 유일한 렌더 패스입니다.
  이름과 달리 단위 삼각형만이 아니라 업로드 메시도 그립니다.
- 파이프라인은 상태 키(종류·색 형식·깊이 형식·깊이 on/off)로 캐시합니다.
  지금은 단위 삼각형용과 인덱스 메시용 두 개를 시작할 때 한 번씩 만들어 두고, 프레임 중에는 새로 만들지 않습니다.
- 메시가 없는 오브젝트는 공유 단위 삼각형 폴백으로 그리고, base color 텍스처는 UV로 샘플링합니다.
  오브젝트마다 descriptor set을 묶고, 변환 행렬(`uMVP`)·색·`useTexture`를 push constant로 넘깁니다.
- 시작할 때 셰이더 계약 검증(`scene_shader_contract`)으로 정점 입력·push constant 크기·샘플러 연결이 파이프라인 기술자와 맞는지 확인합니다.

### Camera (카메라)
- `src/nxt/renderer/camera/camera.hpp`, `camera.cpp`, `projection.hpp`, `camera_controller.hpp`, `camera_controller.cpp`
- `Camera`는 위치(eye)·바라보는 점(target)·위쪽(up)과 FOV·종횡비·근/원거리 평면을 값으로 가집니다.
  잘못된 값(near ≥ far 등)은 생성·갱신 시 명시적 오류로 거부합니다.
- `view()`는 lookAt 뷰 행렬, `projection()`은 원근 투영 행렬을 만듭니다.
  행렬은 캐시하지 않아서 이동·회전·줌 뒤 첫 계산에 바로 반영됩니다.
- `CameraController`는 엔진이 넘긴 프레임 입력(키·마우스 델타·휠)을 카메라 이동으로 바꿉니다.
  WASD는 실제 시선 방향으로, Space/Shift는 카메라 up 축 기준 상승·하강으로, 우클릭 드래그는 회전으로, 중클릭 드래그는 팬으로, 휠은 돌리 또는 속도 배율로 처리하며 입력이 겹칠 때는 우선순위를 정해 둡니다.
- 환경 토글(F1~F3)과 Home/R 복귀는 `CameraController`가 아니라 엔진이 카메라 입력과 분리해 처리합니다 (4-A5).
- pitch는 ±89도로 제한하고 Roll은 고정입니다.

### TextureRegistry (텍스처 레지스트리)
- `src/nxt/renderer/texture/texture_registry.hpp`, `texture_registry.cpp`
- GPU 텍스처(image, view, descriptor set)를 핸들과 함께 보관합니다.
- 비동기 로딩을 위해 `reserve()`로 핸들만 먼저 발급하고, 업로드가 끝나면 `fill()`로 채웁니다.
  예약 상태에서는 `find()`가 `nullptr`이므로 `ScenePass`가 1x1 흰색 fallback으로 그립니다.
- `WorldObject`는 실제 image를 직접 가지지 않고 이 레지스트리의 `TextureHandle`만 들고 있습니다.
- 해제 시 descriptor set을 pool로 돌려준 뒤 view와 image를 파괴합니다.
  아직 채워지지 않은 예약 슬롯은 예약만 취소합니다.

### TextureUploader (텍스처 업로더)
- `src/nxt/renderer/texture/texture_upload.hpp`, `texture_upload.cpp`
- CPU 이미지를 staging에 채우고 device-local image로 복사한 뒤 mipmap을 생성합니다.
- 업로드가 끝나면 image view를 만들고, 공유 sampler와 함께 descriptor set을 한 번 기록합니다.

### TextureSampler (base color sampler 설정)
- `src/nxt/renderer/texture/texture_sampler.hpp`
- set 번호·binding 번호와 base color sampler 파라미터를 한곳에 모읍니다.
- 2-B는 mag/min/mipmap `Linear`, U/V `Repeat`인 sampler 하나를 모든 base color 텍스처가 공유합니다.

---

## 3. 메시가 GPU에 올라가는 과정

```mermaid
flowchart TD
    A["1. AssetManager가 CpuMesh 준비 - 파싱 완료"] --> B["2. AssetLoader::pumpMeshes()가 MeshUploadData 생성"]
    B --> C["3. MeshUploader::upload()가 GPU로 복사"]
    C --> C1["staging 버퍼에 데이터 쓰기"]
    C --> C2["device-local 버퍼로 복사 - command buffer 제출"]
    C --> C3["fence로 GPU 완료 대기"]
    C --> C4["staging, command buffer, fence 파괴"]
    C --> D["4. GpuMesh 생성 - device-local 버퍼 참조"]
    D --> E["5. MeshRegistry::add()로 등록, 핸들 반환"]
    E --> E1["핸들 고갈 시 GpuMesh 버퍼 즉시 파괴 - 누수 방지"]
    E --> F["6. WorldObject에 메시 핸들 할당"]
    F --> G["7. 다음 프레임부터 draw 호출에 사용"]

    classDef step fill:#e1f5fe,stroke:#01579b
    class A,B,C,C1,C2,C3,C4,D,E,E1,F,G step
```

---

## 3.1 텍스처가 GPU에 올라가는 과정 (2-B)

```mermaid
flowchart TD
    A["1. Engine::requestTexture()가 예약 GPU 핸들 즉시 반환"] --> A1["2. worker가 glTF base color 이미지를 RGBA8 CpuImage로 디코딩"]
    A1 --> A2["3. AssetLoader::pumpTextures()가 TextureLoadCompleted를 소비"]
    A2 --> B["4. Engine이 TexturePixelFormat을 RHI format으로 매핑"]
    B --> C["5. Renderer::fillTexture()"]
    C --> D["6. TextureUploader::upload()"]
    D --> D1["staging에 밉 0 기록"]
    D --> D2["buffer-to-image copy"]
    D --> D3["blit으로 나머지 밉 생성"]
    D --> D4["모든 밉을 ShaderReadOnlyOptimal로 전이"]
    D --> D5["fence 대기 후 image view 생성"]
    D --> D6["descriptor set 발급 + image view/sampler 기록"]
    D --> E["7. TextureRegistry::fill() - 예약 슬롯 채움"]
    E --> F["8. WorldObject.texture는 이미 예약 핸들을 들고 있음"]
    F --> G["9. ScenePass가 오브젝트마다 set 0을 bind"]
    G --> H["10. scene.frag가 UV로 sampler2D sampling"]

    classDef step fill:#e1f5fe,stroke:#01579b
    classDef upload fill:#fff3e0,stroke:#e65100
    class A,A1,A2,F,G,H step
    class B,C,E step
    class D,D1,D2,D3,D4,D5,D6 upload
```

- descriptor set은 업로드 중에 만들어지지만, 예약 슬롯이 채워지기 전에는 어떤 프레임도 이 set을 쓰지 않습니다.
  `fill()` 뒤에도 다시 기록하지 않습니다.
- 예약 핸들은 `find()`가 `nullptr`이므로 업로드 완료 전까지 `ScenePass`가 1x1 흰색 fallback을 묶고 `useTexture = 0`으로 sampling을 생략합니다.
- 텍스처 로드 실패는 예약 슬롯을 파괴하고, 해당 오브젝트만 `baseColorFactor` 단색으로 남깁니다.

---

## 4. 컬링 (Culling)

컬링은 화면에 보이지 않는 객체를 미리 걸러내는 작업입니다.

```mermaid
flowchart TD
    A["1. 카메라 프러스텀(frustum) 계산"] --> B["2. 각 객체의 경계 상자(AABB)가 프러스텀과 교차하는지 검사"]
    B --> C["3. 교차하는 객체만 DrawList에 추가"]
    C --> D["4. DrawList를 순서대로 그리기 명령 기록"]

    classDef step fill:#e8f5e9,stroke:#1b5e20
    class A,B,C,D step
```

병렬 컬링은 객체 범위를 여러 청크로 나누어 worker 스레드들이 동시에 검사합니다.
`Scheduler::waitIdle()`로 모든 청크가 끝나면, 청크 순서대로 DrawList에 병합합니다(월드 순서 보존).

---

## 5. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/renderer/renderer.hpp` | Renderer 클래스 선언 |
| `src/nxt/renderer/renderer.cpp` | Renderer 구현 |
| `src/nxt/renderer/mesh/mesh_registry.hpp` | MeshRegistry 선언 |
| `src/nxt/renderer/mesh/mesh_registry.cpp` | MeshRegistry 구현 |
| `src/nxt/renderer/mesh/mesh_upload.hpp` | MeshUploader, GpuMesh 선언 |
| `src/nxt/renderer/mesh/mesh_upload.cpp` | MeshUploader 구현 |
| `src/nxt/renderer/passes/scene_pass.hpp` | ScenePass 선언 |
| `src/nxt/renderer/passes/scene_pass.cpp` | ScenePass 구현 (파이프라인 캐시, 단위 삼각형 폴백) |
| `src/nxt/renderer/passes/scene_shader_contract.hpp` | 셰이더 계약 검증 선언 |
| `src/nxt/renderer/passes/scene_shader_contract.cpp` | SPIR-V 인터페이스 검증 구현 |
| `src/nxt/renderer/texture/texture_registry.hpp` | TextureRegistry 선언 |
| `src/nxt/renderer/texture/texture_registry.cpp` | TextureRegistry 구현 |
| `src/nxt/renderer/texture/texture_upload.hpp` | TextureUploader, GpuTexture 선언 |
| `src/nxt/renderer/texture/texture_upload.cpp` | TextureUploader 구현 |
| `src/nxt/renderer/texture/texture_sampler.hpp` | base color set·binding·sampler 설정 |
| `src/nxt/renderer/camera/camera.hpp` | Camera 선언 (뷰·투영·프러스텀) |
| `src/nxt/renderer/camera/camera.cpp` | Camera 구현 |
| `src/nxt/renderer/camera/projection.hpp` | Projection 계약 (헤더 전용) |
| `src/nxt/renderer/camera/camera_controller.hpp` | CameraController·CameraInput 선언 |
| `src/nxt/renderer/camera/camera_controller.cpp` | CameraController 구현 (Free Fly) |
