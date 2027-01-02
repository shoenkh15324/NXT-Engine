# 02-components — 개별 컴포넌트 설계

이 폴더는 NXT Engine의 **각 모듈별 설계**를 설명합니다.

각 컴포넌트가 어떤 책임을 가지는지, 내부 구조는 어떻게 되는지, 다른 컴포넌트와 어떻게 연결되는지를 다룹니다.

## 문서 목록

| 문서 | 설명 |
|---|---|
| [engine.md](engine.md) | Engine, FrameLoop, World — 엔진 조립과 프레임 루프 |
| [renderer.md](renderer.md) | Renderer, RenderGraph, TransientPool, ScenePass, EnvironmentPass, ShadowPass, CopyPass, BatchList, InstanceUploader, Camera, Mesh/Texture Registry — 렌더링 파이프라인 |
| [bindless-indirect.md](bindless-indirect.md) | Bindless descriptor, Indirect draw, GPU culling, Multi-indirect — GPU-driven rendering 기반 |
| [assets.md](assets.md) | AssetManager, AsyncAssetLoader, glTF 로더, 이미지 디코더 — 메시·텍스처 비동기 로딩 |
| [rhi.md](rhi.md) | RHI, Vulkan 백엔드 — 그래픽스 하드웨어 인터페이스 |
| [platform.md](platform.md) | Window, InputState, 파일 시스템 — 운영체제 창과 입력 |
| [math.md](math.md) | Vec3, Mat4, Transform, Aabb, Frustum — 좌표 변환과 검사 |
| [core.md](core.md) | 진단·메모리·동시성·이벤트·핸들·시간 — 코어 개요 |
| [jobs.md](jobs.md) | Scheduler, WorkerPool, Worker, JobCounter, Job, ThreadSource — 병렬 잡 시스템 |
| [ui.md](ui.md) | `nxt::ui` 중립 UI 계약, Dear ImGui 백엔드, 폰트 아틀라스, UI 패스 연결 (7-A0) |
