# 2-C5 검증 기록 — 전환·종료 스트레스

이 문서는 **"씬을 반복해서 갈아 끼우고, 로딩·업로드·전환 도중에 엔진을 끄면
자원이 새지 않는가"**를 확인한 결과를 정리한다.

---

## 0. 한눈에 보는 결론

| 질문 | 결과 | 의미 |
|---|---|---|
| 정상·손상 씬 100회 전환 | **통과** (정상 75, 손상 25) | 실패한 씬이 이전 씬을 덮어쓰지 않음 |
| 완료 전 전환 주입 | **통과** (14회) | 늦은 완료가 stale로 폐기되고 새 씬에 게시되지 않음 |
| 로딩·업로드·전환 시점 종료 | **통과** (3시점 × 2회) | shutdown이 CPU 요청·예약 GPU 슬롯을 모두 비움 |
| 전환 후 자원 기준선 복귀 | **통과** | CPU 요청 0, GPU mesh 0, GPU texture는 공유 자산만 남음 |
| 검증 레이어 | **VUID/ERROR 0** | Debug + `VK_LAYER_KHRONOS_validation` |
| 반복 스트레스 테스트 | **2/2 통과** | 100회 로딩·언로드, 3단계 종료 주입 |
| 기본 회귀 | **404/404 통과** | 기존 데모 `draws=3`, `--objects`, `--mesh` 유지 |

핵심 한 줄: **"100회 전환과 세 시점 종료 주입 뒤에도 CPU·GPU 생존 자원이
기준선으로 돌아왔고, 검증 레이어 오류가 없었다."**

---

## 1. 무엇을 검증했나

### 1.1 전환 스트레스 (`--stress`)

- App 소유 공유 텍스처를 요청한 직후 씬을 전환한다. 완료가 늦게 도착해도
  공유 자산은 폐기되지 않고 GPU에 게시되어야 한다.
- 매 전환 직후 5프레임을 진행해 지연 파괴(2-C4)를 수거하고, 자원 스냅숏이
  기준선과 같은지 확인한다.
- 정상 씬은 텍스처 1 + 메시 2를 `Scene` 소유로 요청한다.
- 손상 씬은 `gltf/corrupt_json.gltf`, `gltf/corrupt_container.glb`,
  `texture/corrupt_png.gltf`를 요청해 비동기 실패 경로를 탄다.
- 7회마다 한 번은 로딩·업로드가 끝나기 전에 다음 전환을 주입한다.

### 1.2 종료 주입 (`runShutdownStress`)

엔진을 새로 만들고 요청을 넣은 뒤, 다음 세 시점에서 소멸자로 정리한다.

| 시점 | 주입 위치 | 확인하는 것 |
|---|---|---|
| loading | 요청 직후, 프레임 없이 종료 | worker 정지·미완료 요청 해제 |
| upload | 1프레임 뒤 종료 | CPU 준비/업로드 중 예약 슬롯 해제 |
| transition | 3프레임 + `switchScene()` 뒤 종료 | 지연 파괴 목록의 flush |

`AssetLoader::shutdown()`은 종료 시 CPU 요청·CPU 바이트·예약 GPU 슬롯이 모두
0인지 assert로 확인한다.

### 1.3 기준선 스냅숏

`Engine::resourceSnapshot()`이 한 번에 읽는 값이다.

- CPU: 살아 있는 메시/텍스처 요청 수, CpuReady 수, 바이트
- GPU: mesh/texture 수, 예약 슬롯 수, 바이트
- 씬: 논리 Scene 물체 수, World 물체 수

---

## 2. 측정 환경과 재현 방법

| 항목 | 값 |
|---|---|
| 호스트 | Linux (Wayland, libdecor) |
| GPU | Mesa dzn (Microsoft Direct3D12) |
| 검증 레이어 | `VK_LAYER_KHRONOS_validation` (enabled) |
| 빌드 | GCC, C++20, Debug (`build/gcc`) |
| present | immediate |

```bash
# 전환 100회 + 종료 주입 6회
build/gcc/apps/sandbox/sandbox --stress --transitions 100 \
  --log-level info --present immediate

# 반복 스트레스 테스트
ctest --test-dir build/gcc -L stress -R engine_stress --output-on-failure

# 기본 회귀
ctest --test-dir build/gcc -L default --output-on-failure
```

---

## 3. 결과

### 3.1 전환 100회

```
stress: baseline cpu(mesh=0/0/0B texture=0/0/0B)
        gpu(mesh=0/0B texture=2/0res/48B) objects(scene=0 world=0)
stress: transitions=100 corrupt=25 interrupted=14 baselineRestored=true
stress: result status=pass
```

- 실제 GPU 업로드: mesh 132회, texture 69회.
  중단 주입(14회)과 손상 씬(25회)은 업로드 전에 취소되므로 정상 씬 75회의
  최대치(메시 150, 텍스처 75)보다 작다.
- 기준선의 `gpu texture=2`는 1x1 흰색 fallback 1장 + App 소유 공유 텍스처 1장이다.
  씬 소유 자원은 전환 뒤 모두 0으로 돌아왔다.

### 3.2 종료 주입

```
stress: shutdown injected phase=loading repeat=0
stress: shutdown injected phase=upload repeat=0
stress: shutdown injected phase=transition repeat=0
stress: shutdown injected phase=loading repeat=1
stress: shutdown injected phase=upload repeat=1
stress: shutdown injected phase=transition repeat=1
stress: result status=pass
```

여섯 번 모두 `assets shutdown: meshLive=0 meshCpuReady=0 meshBytes=0
textureLive=0 textureCpuReady=0 textureBytes=0`으로 끝났다.

### 3.3 회귀

| 실행 | 결과 |
|---|---|
| 기본 데모 | `demo scene requested: meshes=3 textures=2`, `draws=3` |
| `--objects 1000` | `world built: objects=1000`, `draws=676` |
| `--mesh gltf/triangle.glb` | `draws=1` |
| 기본 테스트 | 404/404 |
| 스트레스 테스트 | 2/2 |

---

## 4. 이번 단계에서 고친 수명 버그

스트레스를 실제 업로드까지 진행시키면서 다음 문제를 확인하고 고쳤다.

1. **씬 세대 전달 누락** — `AssetLoader::setSceneGeneration()`이 값을 자기
   멤버에만 저장하고 `AsyncAssetLoader`로 전달하지 않았다. 그래서 실제
   `switchScene()` 뒤 새 씬 요청의 완료까지 모두 stale로 폐기되어 씬이 비었다.
2. **미완료 요청 누적** — 전환 시 이전 씬의 pending 메시/텍스처를 취소하지 않아
   `AssetManager` 요청이 Loading에 남고 예약 GPU 텍스처 슬롯이 새었다.
   `cancelPendingSceneWork()`로 메시는 모두, 텍스처는 Scene 소유만 취소한다.
3. **텍스처 바인딩 누적** — 업로드된 CPU→GPU 바인딩을 씬 언로드에서 제거하지
   않아 전환마다 `textureBindings_`가 늘었다. 씬 소유 핸들만 제거한다.
4. **Scene span 무효화** — `unloadScene()`이 `scene_.ownedMeshes()` span을 들고
   `scene_.clear()`를 불러 vector 저장소를 가리키는 view가 무효였다. 값으로
   복사한 뒤 비우도록 바꿨다.
5. **공유 자산 stale 폐기** — App 소유 텍스처는 씬 세대에 묶지 않아(세대 0)
   전환이 늦은 완료를 버리지 않는다. 공유 자산은 앱 수명 동안 유지된다.

---

## 5. 한계

- 100회는 확률적 보증이 아니다. 실제로 실행된 interleaving만 덮는다.
- GPU 실행은 창·디바이스가 있는 환경에서만 가능하다. 단위 테스트는 CPU
  로딩·소유권·세대 전환까지만 덮는다.
- dzn은 conformant 구현이 아니므로 절대 수치보다 기준선 복귀와 오류 0을
  판정 대상으로 삼는다.
- TSan은 이 단계에서 별도로 돌리지 않았다. 로딩 worker와 메인 스레드의 경계는
  기존 `AsyncAssetLoader` 계약(pump만 완료 반영)과 스트레스 테스트가 덮는다.
