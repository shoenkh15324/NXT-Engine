# 03-sequences — 실행 시퀀스

이 폴더는 NXT Engine의 **실행 흐름**을 설명합니다.

코드가 실제로 어떤 순서로 실행되는지, 초기화부터 종료까지의 시퀀스를 다룹니다.

## 문서 목록

| 문서 | 설명 |
|---|---|
| [initialization.md](initialization.md) | 엔진 초기화 — 창, 디바이스, 렌더러, 잡 시스템 조립 |
| [frame.md](frame.md) | 프레임 처리 — 이벤트 → 명령 기록 → 제출 → 표시 |
| [rendering.md](rendering.md) | 컬링과 그리기 — 병렬 컬링, DrawList, descriptor binding, ScenePass |
| [performance.md](performance.md) | 프레임 성능 표본 — Profiler, FrameStats, p50/p95 |
| [lifecycle.md](lifecycle.md) | 리사이즈와 종료 — recreate, 역순 해제, Scheduler stop/join |
| [job-runtime.md](job-runtime.md) | 잡 런타임 상세 — Scheduler→WorkerPool→Worker→JobCounter 시퀀스 |
| [scene-lifecycle.md](scene-lifecycle.md) | 씬 수명 — 오브젝트 추가·게시·전환·언로드와 세대 |
