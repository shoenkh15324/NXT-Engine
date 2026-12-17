# App Content

이 디렉터리는 샌드박스 기본 데모가 사용하는 애플리케이션 콘텐츠이다.
테스트·회귀용 자산은 `tests/fixtures/` 아래에 따로 둔다.

## 구성

| 경로 | 설명 | 출처 |
|---|---|---|
| `mesh/metal_sphere.gltf` + `.bin` | 64x32 UV 구 메시 (반지름 0.5, 스무스 노멀) | 직접 생성 |
| `mesh/wood_cube.gltf` + `.bin` | 1m 정육면체 메시 (면별 노멀·UV) | 직접 생성 |
| `mesh/boombox.gltf` + `.bin` | 라디오 메시, 지원 속성만 남기도록 정리 | Khronos glTF-Sample-Assets `BoomBox` (CC0) |
| `mesh/avocado.gltf` + `.bin` | 아보카도 메시, 지원 속성만 남기도록 정리 | Khronos glTF-Sample-Assets `Avocado` (CC0) |
| `texture/metal_plate_1k.jpg` | 금속 판 base color | Poly Haven `metal_plate` (CC0) |
| `texture/wood_planks_1k.jpg` | 나무 판자 base color | Poly Haven `brown_planks_03` (CC0) |
| `texture/boombox_basecolor_1k.jpg` | 라디오 base color | Khronos glTF-Sample-Assets `BoomBox` (CC0) |
| `texture/avocado_basecolor_1k.jpg` | 아보카도 base color | Khronos glTF-Sample-Assets `Avocado` (CC0) |

각 `texture/*.gltf`는 NXT 로더가 요구하는 base color 텍스처 참조 래퍼이며,
`texture/quad.bin`을 공유한다. 이미지 파일은 저장소 크기를 줄이기 위해 1K JPEG로
다운스케일했다.

## 원본과 라이선스

- Khronos glTF-Sample-Assets (BoomBox, Avocado): CC0 1.0 Universal
  - https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/BoomBox
  - https://github.com/KhronosGroup/glTF-Sample-Assets/tree/main/Models/Avocado
- Poly Haven textures (metal_plate, brown_planks_03): CC0
  - https://polyhaven.com/a/metal_plate
  - https://polyhaven.com/a/brown_planks_03
