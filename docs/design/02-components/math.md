# 수학 (Math) 설계

좌표 변환과 검사에 쓰는 기본 수학 타입입니다.
이 모듈은 GPU도, 파일도 모릅니다.
순수한 값 계산만 합니다.

---

## 1. 좌표계 규약

이 엔진은 오른손 좌표계를 씁니다.

- 카메라는 **-Z 방향**을 바라봅니다.
- **Y축이 위쪽**입니다.
- X축은 오른쪽입니다.

오브젝트의 점은 보통 다음 순서로 화면 좌표가 됩니다.

```text
클립 좌표 = 투영 행렬 × 뷰 행렬 × 모델 행렬 × 점
```

모델 행렬은 오브젝트 자신의 이동·회전·크기를, 뷰 행렬은 카메라 기준 변환을, 투영 행렬은 원근 왜곡을 담당합니다.
곱셈 순서를 바꾸면 결과가 달라지므로 항상 이 순서를 지킵니다.

행렬은 **열 우선(column-major)** 으로 저장합니다.
즉 메모리에는 열이 먼저 오고, `operator()(row, column)`로 행·열 순서의 수학 표기대로 접근합니다.
셰이더의 `mat4`와 같은 배치입니다.

---

## 2. 핵심 타입

| 타입 | 파일 | 역할 |
|---|---|---|
| **Vec3** | `src/nxt/math/vec3.hpp` | 3차원 벡터. 덧셈·뺄셈·스칼라 곱셈·내적(`dot`)·외적(`cross`)·길이·정규화를 제공합니다. 크기가 12바이트라 정점 데이터로 바로 쓸 수 있습니다. |
| **Mat4** | `src/nxt/math/mat4.hpp` | 4x4 행렬. 행렬끼리의 곱셈과 점 변환(`transformPoint`)을 제공합니다. 기본값은 단위 행렬이며 GPU `mat4`/SSE 정렬 계약을 위해 `alignas(16)`입니다. |
| **Transform** | `src/nxt/math/transform.hpp` | 이동·회전·크기로 모델 변환을 표현합니다. `matrix()`가 `T * Rz * Ry * Rx * S` 행렬을 만듭니다. |
| **Aabb** | `src/nxt/math/aabb.hpp` | 축에 평행한 경계 상자(min~max)입니다. 변환하면 여덟 꼭짓점을 모두 변환해 새 상자를 만듭니다. |
| **Frustum** | `src/nxt/math/frustum.hpp` | 카메라가 볼 수 있는 절단된 피라미드 영역입니다. 뷰·투영 행렬에서 여섯 평면을 뽑아 만듭니다. |

### Transform의 적용 순서

`Transform`의 행렬은 `T * Rz * Ry * Rx * S`입니다.
열 벡터 규약이라 점에는 **크기 → X 회전 → Y 회전 → Z 회전 → 이동** 순으로 적용됩니다.
예를 들어 "옆으로 2배 키운 뒤 돌리고, 마지막에 제자리로 옮긴다"는 뜻입니다.

---

## 3. 검사에 쓰는 도구

| 함수 | 하는 일 |
|---|---|
| `transformed(bounds, matrix)` | AABB의 꼭짓점 여덟 개를 행렬로 변환해 새 AABB를 만듭니다. 회전이 섞이면 보수적(조금 크게 잡는) 상자가 됩니다. |
| `intersects(bounds, frustum)` | AABB가 프러스텀과 겹치는지 봅니다. 컬링에서 화면 밖 오브젝트를 버릴 때 씁니다. |
| `rayIntersect(bounds, origin, direction)` | 광선이 AABB에 닿는지 보고 진입 거리를 돌려줍니다. 마우스 피킹에서 씁니다. 닿지 않으면 `std::nullopt`입니다. |
| `Frustum::fromViewProjection(m)` | 뷰·투영 행렬에서 프러스텀 평면 여섯 개를 추출합니다. |

판정은 보수적입니다.
실제로는 밖에 있는데 겹친다고 남기는 경우는 있어도, 안에 있는 오브젝트를 잘못 버리는 경우는 없습니다.
그리기 비용이 조금 늘어나는 쪽이 화면이 깨지는 것보다 낫기 때문입니다.

---

## 4. 코드 위치

| 파일 | 역할 |
|---|---|
| `src/nxt/math/vec3.hpp` | Vec3, dot, cross, length, normalized |
| `src/nxt/math/mat4.hpp` | Mat4, 행렬 곱셈·점 변환, translation·rotation·scale·lookAt·perspective 생성 |
| `src/nxt/math/transform.hpp` | Transform (이동·회전·크기 → 모델 행렬) |
| `src/nxt/math/aabb.hpp` | Aabb, transformed, intersects, rayIntersect |
| `src/nxt/math/frustum.hpp` | Frustum, fromViewProjection, clipSpace |
