# VolumetricRayMarchPass — 볼류메트릭 레이 마칭 패스

Phase 6-B/6-C에서 추가된 정적 볼륨 시각화 패스를 처음 보는 사람을 위해 정리합니다.
표면을 그리는 ScenePass와 별도로, **3D 볼륨 텍스처 안을 광선이 지나가며 색을 누적**해 그립니다.

---

## 1. 구성 요소

| 구성 | 역할 |
|---|---|
| `VolumeTexture` | 3D 볼륨 이미지·뷰·샘플러를 소유합니다. 초기 절차적 볼륨이 준비되고, 6-C2 이후 데이터셋 업로드로 교체됩니다. |
| `VolumeTransferFunction` | 밀도 값을 색·투명도로 바꾸는 1D LUT(256×1 RGBA32F)를 소유합니다. |
| `VolumetricRayMarchPass` | 씬 색 위에 볼륨을 알파 블렌딩으로 합성하는 레이 마칭 패스를 기록합니다. |
| `TransferFunctionModel` | TF 프리셋·컬러맵·제어점·LUT 해시·직렬화 계약입니다 (6-C3). |

---

## 2. 활성화와 순서

- `RenderFeatures::volumetric`이 `true`이고 셰이더가 준비되면 활성화됩니다.
- 패스 순서는 **sky → scene → grid → particle volume → volumetric ray march → postprocess/copy**입니다.
- 볼륨은 `sceneTarget` 색을 `Load`로 이어받아 알파 블렌딩으로 얹습니다.
- 깊이 버퍼는 읽지 않으므로 `depthLoadOp = DontCare`, `storeDepth = false`로 기록합니다.

---

## 3. 입력과 GPU 자원

- `volumeTexture`는 `Sampled` 상태로 그래프에 import됩니다.
- 전송 함수 LUT는 `VolumeTransferFunction`의 descriptor set으로 바인딩됩니다.
- 레이 마칭 스텝 수(`rayMarchSteps`)는 push constant로 전달되며, `setRayMarchSteps()`로 프레임 중 파이프라인 재생성 없이 바꿀 수 있습니다.
- `volumeSize`는 `VolumeTexture`의 해상도이며 Rebuild 파라미터입니다.

---

## 4. 데이터셋 연결 (6-C)

```text
DatasetService (요청·교체·취소·상태)
   → AssetLoader::pump() (프레임 예산 매핑·업로드)
   → Renderer::begin/appendVolumeUpload (스테이징)
   → VolumeTexture 활성 이미지 원자적 교체
   → VolumetricRayMarchPass descriptor 재바인딩
```

- 새 데이터셋이 `Ready`가 되기 전까지 이전 볼륨을 계속 렌더합니다.
- 업로드 실패·취소 시 새 임시 자원만 정리하고 기존 활성 볼륨을 유지합니다.
- 데이터셋 포맷·상태·오류·파라미터 계약은 [dataset-contract.md](../../../assets/dataset-contract.md)와 [data-parameters.md](../data-parameters.md)에 있습니다.

---

## 5. 전송 함수(LUT) 연결

- `TransferFunctionModel`에서 `generateTransferFunctionLut()`로 결정적 LUT를 만들고,
  예산이 필요하면 `generateTransferFunctionLutRange()`로 여러 프레임에 나눠 업로드합니다.
- `Engine::setTransferFunction()`/`setTransferFunctionPreset()`이 검증·업로드 예약을 담당하고,
  완료 프레임에서 GPU LUT를 원자적으로 교체합니다.
- 모델·프리셋·직렬화·해시 계약은 `src/nxt/renderer/passes/volumetric/transfer_function_model.*`에 있습니다.

---

## 6. 관련 파일

- `src/nxt/renderer/passes/volumetric/volumetric_ray_march_pass.*`
- `src/nxt/renderer/passes/volumetric/volume_transfer_function.*`
- `src/nxt/renderer/passes/volumetric/transfer_function_model.*`
- `src/nxt/renderer/texture/volume_texture.*`
- `shaders/volumetric/volume_ray_march.frag`
- `docs/benchmarks/phase6/phase6-b4.md`, `phase6-c4.md`
