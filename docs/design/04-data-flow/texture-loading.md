# 텍스처 로딩 데이터 흐름 (2-B)

glTF의 base color 이미지가 어떻게 읽혀서 GPU 텍스처가 되고, 어떤 순서로 셰이더에 연결되는지 설명합니다.

- 입력 계약: [texture-contract.md](../../assets/texture-contract.md)
- 관련 로드맵: [phase2.md](../../roadmap/phase2.md) §5 (2-B1 ~ 2-B4)
- 시간 순서·취소·종료: [03-pipeline/async-asset-loading.md](../03-pipeline/async-asset-loading.md)

---

## 1. 전체 데이터 흐름

```mermaid
flowchart LR
    subgraph FS["파일 시스템 (platform)"]
        FS1["glTF + PNG/JPEG 읽기"]
    end
    subgraph Decode["이미지 디코딩 (assets)"]
        D1["gltf_texture: baseColorTexture 참조 해석"]
        D2["image_decoder: PNG/JPEG → RGBA8"]
        D3["CpuImage: 밉 0 픽셀"]
    end
    subgraph Upload["GPU 업로드 (renderer/TextureUploader)"]
        U1["staging에 밉 0 기록"]
        U2["buffer-to-image copy"]
        U3["blit으로 mipmap 생성"]
        U4["ShaderReadOnlyOptimal 전이"]
        U5["image view 생성"]
        U6["descriptor set 발급·기록"]
    end
    subgraph Registry["텍스처 등록 (renderer/TextureRegistry)"]
        R1["GpuTexture + TextureHandle"]
    end
    subgraph Draw["그리기 (renderer/ScenePass)"]
        G1["SceneProxy.texture 조회"]
        G2["set 1 binding 0 bind"]
        G3["scene.frag가 sampler2D sampling"]
    end

    FS1 --> D1
    D1 --> D2
    D2 --> D3
    D3 --> U1
    U1 --> U2
    U2 --> U3
    U3 --> U4
    U4 --> U5
    U5 --> U6
    U6 --> R1
    R1 --> G1
    G1 --> G2
    G2 --> G3

    classDef fs fill:#e1f5fe,stroke:#01579b
    classDef decode fill:#e8f5e9,stroke:#1b5e20
    classDef upload fill:#fff3e0,stroke:#e65100
    classDef registry fill:#e0f2f1,stroke:#004d40
    classDef draw fill:#fce4ec,stroke:#880e4f

    class FS1 fs
    class D1,D2,D3 decode
    class U1,U2,U3,U4,U5,U6 upload
    class R1 registry
    class G1,G2,G3 draw
```

> 스레드 경계: 파일 읽기·디코딩(단계 1~2)은 로딩 전용 worker에서, GPU 업로드·등록(단계 3~4)은 메인 스레드의 `AssetLoader::pump()`에서 프레임 예산 안에 수행됩니다.

---

## 2. 단계별 상세

### 단계 1: 텍스처 요청 (engine/Engine)

- 앱이 `--texture`로 glTF 경로를 넘기면 `Engine::requestTexture()`가 호출됩니다.
- `Engine::requestTexture()`는 `Renderer::reserveTexture()`로 GPU 핸들 슬롯을 먼저 예약해 즉시 반환하고, `AsyncAssetLoader::requestTexture()`에 디코딩 잡을 제출합니다.
- 반환된 예약 핸들은 바로 `SceneProxy.texture`에 넣을 수 있습니다.
  `fillTexture()` 전에는 `TextureRegistry::find()`가 `nullptr`이므로 `ScenePass`가 1x1 흰색 fallback으로 그립니다.
- 경로는 `EngineDesc::contentRoot` 기준 상대 경로입니다.

### 단계 2: 이미지 참조 해석과 디코딩 (assets, 로딩 worker)

- `AsyncAssetLoader`의 worker가 `loadGltfTexture()`를 호출합니다.
- `loadGltfTexture()`가 primitive의 `baseColorTexture`와 `images`/`textures`를 읽습니다.
- 외부 파일, `data:` URI, GLB bufferView 세 가지 저장 위치를 지원합니다.
- `image_decoder`가 PNG/JPEG를 RGBA8로 디코딩합니다.
  세로 뒤집기는 하지 않습니다.
- `TexturePixelFormat::Rgba8Srgb`는 base color, `Rgba8Linear`는 일반 수치 데이터입니다.
- 메시가 `baseColorTexture`를 참조하지 않으면 `no_texture_reference`를 돌려줍니다.
  이는 실패가 아니므로 엔진은 INFO 로그만 남기고, `AssetLoader::pump()`가 예약 핸들을 파괴해 단색 `baseColorFactor` 경로로 되돌립니다.

### 단계 3: GPU 업로드 (engine/AssetLoader::pump → renderer/TextureUploader)

- `AssetLoader::pump()`가 `TextureLoadCompleted`를 소비한 뒤, `CpuReady` 이미지를 `uploadsPerFrame`·`uploadBytesPerFrame` 예산 안에서 하나씩 올립니다.
- `TextureUploadData`(픽셀·크기·RHI format)를 받아 업로드 계획을 세웁니다.
- staging 버퍼에 밉 0을 복사하고, command buffer로 buffer-to-image copy를 기록합니다.
- 밉이 2개 이상이면 이전 밉을 원본으로 blit합니다.
  이를 위해 이미지는 `Sampled | TransferDst | TransferSrc` usage로 만듭니다.
- 모든 밉을 `ShaderReadOnlyOptimal`로 전이하고 fence로 완료를 기다립니다.
- fence가 신호된 뒤 image view를 만들고, 공유 sampler와 함께 descriptor set을 **한 번만** 기록합니다.
  이 시점에는 아직 registry의 예약 슬롯이 비어 있으므로 어떤 프레임도 이 set을 사용하지 않습니다.

### 단계 4: 텍스처 등록 (renderer/TextureRegistry)

- `Renderer::reserveTexture()`가 핸들 슬롯만 예약하고, 업로드가 끝나면 `Renderer::fillTexture()`가 `TextureRegistry::fill()`로 예약 슬롯을 채웁니다.
- `GpuTexture`(image, view, descriptor set, format, 크기, 밉 수)를 핸들과 함께 보관합니다.
- `SceneProxy`는 image를 직접 가지지 않고 `TextureHandle`만 가집니다.
- 해제 시 descriptor set을 pool로 돌려준 뒤 image view와 image를 파괴합니다.
  아직 채워지지 않은 예약 슬롯은 예약만 취소합니다.

### 단계 5: 그리기 (renderer/ScenePass)

- 오브젝트마다 `SceneProxy.texture`를 조회해 descriptor set을 고릅니다.
- 텍스처가 없거나 레지스트리에 없으면 Renderer가 만든 1x1 흰색 텍스처의 set을 묶고 `useTexture = 0`을 push constant로 넘깁니다.
- `scene.vert`는 `TEXCOORD_0`를 flat이 아닌 varying으로 넘기고, `params.x`(useTexture)만 flat으로 넘깁니다.
- `scene.frag`는 `useTexture > 0.5`일 때만 `texture(baseColorTexture, fragTexCoord)`를 호출해 `baseColorFactor`에 곱합니다.
- 인스턴스 경로에서도 배치 키의 텍스처로 같은 set 1을 bind하며, 텍스처가 없거나 예약 상태면 같은 fallback과 `useTexture = 0`을 씁니다.

---

## 3. 실패와 대체

| 상황 | 결과 | 화면 |
|---|---|---|
| `no_texture_reference` | INFO 로그, 예약 슬롯 파괴 | `baseColorFactor` 단색 |
| 이미지 없음·손상·상한 초과 | ERROR 로그, 예약 슬롯 파괴 | `baseColorFactor` 단색 |
| 텍스처 업로드 실패 | ERROR 로그, 예약 슬롯 파괴 | `baseColorFactor` 단색 |
| 정상 | 예약 핸들 유효 → `fill()` 후 샘플링 | UV로 샘플링 |

- 실패는 텍스처 요청만 실패시킵니다.
  메시와 기존 씬은 바뀌지 않습니다.
- renderer의 1x1 흰색 텍스처는 **binding filler**입니다.
  실패 대체 텍스처가 아니며, `useTexture = 0`이므로 샘플링 결과에 영향을 주지 않습니다.

---

## 4. 수명과 동기화

- sampler, descriptor set layout, descriptor pool은 Renderer가 소유하며 모든 set보다 오래 삽니다.
- 예약 핸들은 GPU 자원을 소유하지 않습니다.
  `fill()` 전에는 `find()`가 `nullptr`이고, 실패·취소 시 `TextureRegistry::remove()`가 예약만 취소합니다.
- descriptor set은 텍스처 하나당 하나이며 업로드 직후 한 번만 기록합니다.
  프레임 중 갱신하지 않으므로 in-flight 제출과 경쟁하지 않습니다.
- pipeline layout이 set layout을 참조하므로 종료 시 pipeline을 set layout보다 먼저 해제합니다.
- 텍스처 해제는 GPU가 마지막으로 읽은 제출이 끝난 뒤(`waitIdle` 이후) 수행합니다.
- descriptor pool은 free 가능한 flag로 만들고, 텍스처 해제 시 set을 반환합니다.

---

## 5. 런타임 확인

Debug 빌드는 Vulkan 검증 레이어를 자동으로 켭니다.

```bash
# PNG 텍스처
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture \
  --mesh uv_quad.gltf --texture uv_quad.gltf \
  --benchmark --warmup 120 --frames 60 --log-level info

# 서로 다른 텍스처 두 개 (PNG + JPEG)
./build/gcc/apps/sandbox/sandbox \
  --content tests/fixtures/texture \
  --mesh uv_quad.gltf --mesh uv_quad.gltf \
  --texture uv_quad.gltf --texture uv_quad_jpeg.gltf \
  --benchmark --warmup 120 --frames 60 --log-level info
```

정상 로그:

```text
[INFO][Assets][Loaders] texture load timing: handle=1 path=uv_quad.gltf sampler=0 queue=0.010ms read=0.020ms decode=0.100ms publish=0.050ms requestToCpuReady=0.180ms
[INFO][Assets][Loaders] texture upload timing: handle=1 path=uv_quad.gltf staging=32B mips=3 upload=0.400ms requestToGpuReady=0.700ms
[INFO][Renderer][Texture] gpu texture ready: handle=1 size=4x2 mips=3 bytes=64 set=0x3a...
[INFO][Assets][Loaders] mesh load requested: count=2 textures=2
[INFO][Engine][FrameLoop] benchmark: result status=ok ... draws=2
```

`Validation Error`가 없어야 합니다.
서로 다른 텍스처는 서로 다른 `set=0x...` 값을 가집니다.

---

## 6. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/engine/engine.cpp` | `requestTexture`, `AssetLoader::pump` 텍스처 업로드, 실패 시 예약 핸들 정리 |
| `src/nxt/assets/loading/async_asset_loader.hpp` | 비동기 텍스처 디코딩·완료 이벤트 |
| `src/nxt/assets/gltf/gltf_texture.hpp/.cpp` | glTF base color 이미지 참조 해석 |
| `src/nxt/assets/image/image_decoder.hpp/.cpp` | PNG/JPEG 디코딩 |
| `src/nxt/assets/texture/texture_contract.hpp` | 오류·크기·색 공간·sampler 계약 |
| `src/nxt/renderer/texture/texture_upload.hpp/.cpp` | 업로드, mipmap, descriptor set 기록 |
| `src/nxt/renderer/texture/texture_registry.hpp/.cpp` | GPU 텍스처 핸들 소유, `reserve()`/`fill()`/`remove()` |
| `src/nxt/renderer/texture/texture_sampler.hpp` | set/binding 번호, base color sampler 설정 |
| `src/nxt/graphics/rhi/resource/sampler.hpp` | RHI Sampler |
| `src/nxt/graphics/rhi/resource/descriptor.hpp` | descriptor layout/pool/set |
| `src/nxt/renderer/passes/scene/scene_pass_record.cpp` | 오브젝트별 set binding, UV 입력 |
| `shaders/scene/scene.vert`, `shaders/scene/scene.frag` | UV 전달, sampler2D sampling |
