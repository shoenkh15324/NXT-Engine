```mermaid
sequenceDiagram
    autonumber
    actor App as 앱 (Sandbox)
    participant Engine
    participant Window as 윈도우 (Platform)
    participant RHI as Vulkan 백엔드<br/>(Instance·Device·Swapchain)
    participant FrameLoop
    participant Renderer
    participant Jobs as 프레임 잡<br/>(Scheduler·Workers)
    participant Assets as 에셋 로더 (Engine)
    participant Async as 비동기 로더<br/>(AsyncAssetLoader)
    participant Manager as AssetManager (CPU)
    participant LoadJobs as 로딩 워커
    participant State as Scene·World·DrawList

    Note over App,State: 엔진은 조립과 순서, FrameLoop는 타이밍과 동기화, Renderer는 그리기 내용을 담당한다

    rect rgba(227,242,253,0.35)
    App->>Engine: create(EngineDesc)
    Engine->>Window: createWindow()
    Window-->>Engine: 창 소유권(unique_ptr), 실패 시 nullptr
    Engine->>RHI: Instance::create(appName)
    Engine->>RHI: createSurface(window)
    Engine->>RHI: createDevice(surface)
    Engine->>RHI: Swapchain::create(device, surface, presentMode, extent)
    Engine->>Jobs: start(ThreadSource)로 워커 스레드 시작
    Engine->>Renderer: 생성 (device, scheduler, RendererDesc)
    Engine->>Assets: 생성 (renderer, world, scene 참조)
    Assets->>Async: start()로 로딩 전용 워커 시작
    Async->>Async: 완료 이벤트 핸들러 등록 (CpuReady/Failed/stale 판정 지점)
    Engine->>FrameLoop: create(device, swapchain, recordFrame 콜백)
    Engine->>Renderer: setResourceDeletion(FrameLoop의 지연 파괴 큐 연결)
    Note over Engine,State: Engine이 모두 소유한다. 멤버 선언 순서가 생성 순서이며 파괴는 그 역순이다
    end

    rect rgba(232,245,233,0.35)
    App->>Assets: requestTexture(path, ownership)<br/>또는 requestMesh(path, placement)
    Assets->>Renderer: reserveTexture()로 GPU 슬롯 예약 (로딩 중 흰색 fallback)
    Assets->>Async: requestMesh / requestTexture 등록
    Async->>Manager: 요청 슬롯 생성 후 Queued → Loading
    Async->>LoadJobs: 파싱 잡 제출 (Pending*Load 저장소 캡처)
    Async-->>Assets: CPU 핸들 반환
    Assets-->>App: CPU 핸들 반환 (GPU 핸들이 아님)
    Assets->>State: Scene에 논리 물체만 등록 (아직 World 프록시 없음)
    Note over LoadJobs,Async: 로딩 워커는 메인 프레임 진행과 병행해 파싱만 수행한다
    end

    App->>Engine: run() (벤치마크면 runBenchmark())
    loop 매 프레임 pumpFrame()
        Engine->>Window: pollEvents() / inputState()
        alt 창이 닫힘
            Engine-->>App: WindowClosed로 run 종료
        else 열려 있음
            Engine->>Jobs: waitIdle() (이전 제출 잡 완료 보장)
            Engine->>Engine: 이벤트 큐 consume + 핸들러 디스패치 (메인 스레드 경계)

            LoadJobs-->>Async: 완료 이벤트 publish (핸들·오류·세대만, 데이터는 Pending 저장소)
            Engine->>Assets: pump() (기록 전, 이번 프레임 게시를 위해)
            Assets->>Async: pump()로 완료 이벤트 소비
            Async->>Manager: complete (CpuReady) / fail (Failed) / stale 폐기
            loop pending 에셋 스캔 (pumpTextures → pumpMeshes, UploadBudget 공유)
                Assets->>Manager: state / resolve 조회
                alt CpuReady이고 프레임 예산(1개·바이트) 안
                    alt 텍스처
                        Assets->>Renderer: fillTexture (예약 슬롯 채우기)
                    else 메시
                        Assets->>Renderer: createMesh (메시 업로드)
                    end
                    Renderer-->>Assets: GPU 핸들
                    Assets->>State: World에 SceneProxy 게시
                    Assets->>Manager: CPU 사본 unload
                    Note over Assets,Manager: Scene 소유 GPU 핸들은 언로드 추적 목록에 기록
                else 아직 Loading 또는 예산 부족
                    Assets->>Assets: 다음 프레임으로 미룸 (deferred)
                else Failed / 취소됨 / 단일 자원 상한 초과
                    Assets->>Manager: unload 및 정리 (텍스처는 예약 슬롯 파괴)
                end
            end

            alt 최소화 (너비 또는 높이 0)
                Engine->>Engine: 16ms 대기 후 Skipped (CPU 100% 방지)
            else 창 크기와 swapchain 크기 불일치
                Engine->>FrameLoop: recreate(windowExtent)
                FrameLoop->>RHI: fence 대기 + device idle 후 swapchain·레인·깊이 재생성
                Engine->>Engine: 카메라 aspect 갱신
            end

            Engine->>Engine: 환경 키 / 카메라 입력 / 피킹 처리 (기록 직전)

            opt 예약한 캡처 프레임에 도달
                Engine->>FrameLoop: requestCapture()
            end

            rect rgba(255,243,224,0.4)
            Engine->>FrameLoop: frame()
            FrameLoop->>RHI: waitFence(레인) + 지연 파괴 회수 (백프레시)
            FrameLoop->>RHI: acquireNextImage(acquireSem[레인])
            alt acquire 실패 (OutOfDate)
                FrameLoop-->>Engine: OutOfDate 반환
            else 이미지 획득 성공
                FrameLoop->>Engine: recordFrame(encoder, FrameTarget) 콜백
                Engine->>Engine: 카메라 view/projection/frustum 계산
                Engine->>Renderer: cull(world, frustum)
                Renderer->>Jobs: parallelFor로 청크 제출
                loop 각 워커
                    Jobs->>Jobs: 자기 청크만 컬링해 DrawListChunk 작성
                end
                Jobs-->>Renderer: 청크 완료
                Renderer->>Jobs: waitIdle()
                Renderer->>State: 제출 순서대로 DrawList 병합 (월드 순서 유지)
                Engine->>Renderer: features.instancing이면 buildBatches(drawList, batchList)
                Engine->>Engine: 방향광 방향·색·ambient와 FrameContext 구성 (환경, DrawList, BatchList)
                Engine->>Renderer: record(encoder, FrameContext, world)
                Renderer->>RHI: 인스턴스 업로드와 RenderGraph 실행 (Shadow / Sky / Scene / Grid / Copy 패스)
                Renderer-->>Engine: 씬 draw call 수
                Engine-->>FrameLoop: 씬 draw call 수 반환
                opt 캡처가 요청됨
                    FrameLoop->>RHI: barrier + 색상 이미지를 스테이징 버퍼로 복사 + barrier (같은 제출 안)
                end
                FrameLoop->>RHI: resetFence 후 submit (wait acquire, signal present[이미지], fence[레인])
                FrameLoop->>RHI: present(이미지, presentSem[이미지])
                alt present 실패 (OutOfDate)
                    FrameLoop-->>Engine: OutOfDate 반환 (제출은 이미 됐고 레인은 전진)
                else 성공
                    FrameLoop-->>Engine: Presented 반환
                end
            end
            end

            alt FrameLoop가 OutOfDate를 반환
                Engine->>FrameLoop: recreate(windowExtent)
                Engine->>Engine: Skipped로 처리 (제시 프레임으로 세지 않음)
            else 정상 제시
                Engine->>Engine: presentedFrames 증가
            end

            opt 1초 경과
                Engine->>Engine: 프레임 요약 로그 (p50/p95, 이벤트·에셋 통계)
            end
        end
    end

    opt 캡처를 예약한 경우
        App->>Engine: takeCapturedFrame()
        Engine->>FrameLoop: takeCapturedFrame()
        FrameLoop->>RHI: 캡처 레인 fence 대기 후 스테이징 메모리 맵
        FrameLoop-->>App: 픽셀 바이트 (CapturedFrame)
        App->>App: 해시 계산 / PPM 저장 / JSON 기록
    end

    rect rgba(227,242,253,0.35)
    Note over App,Engine: 창이 닫혀 run이 끝난 뒤 Engine을 파괴한다
    App->>Engine: ~Engine (unique_ptr 해제)
    Engine->>Assets: shutdown (renderer가 살아 있을 때 예약 슬롯·CPU 요청 정리)
    Engine->>FrameLoop: reset (~FrameLoop가 fence 대기, device idle, 지연 파괴 flush, 레인·깊이 파괴)
    Engine->>Jobs: stop() + join()
    Engine->>Renderer: reset (패스와 GPU 레지스트리 자원 해제)
    Engine->>RHI: Swapchain/Device 해제, destroySurface, Instance 해제
    Engine->>Window: reset (가장 나중에 파괴)
    end
```

`recordFrame`은 컬링 뒤에 배치 목록을 만들고, 조명·환경·배치 정보를 `FrameContext`에 담아 Renderer에 넘깁니다.
Renderer는 `RenderGraph`에 다음 순서로 패스를 선언하고 실행합니다.

1. **ComputePass** — 후처리 gain 이미지를 compute로 생성합니다 (5-C3).
2. **IBL 생성 패스** — irradiance·prefilter·BRDF LUT를 GPU에서 생성하며, 첫 프레임에만 선언됩니다 (5-D3).
3. **ShadowPass / sky / ScenePass / grid** — 그림자·하늘·씬·기준면을 그립니다 (Phase 4).
4. **PostProcessPass** — HDR bloom 추출·blur·ACES tonemap으로 swapchain에 출력합니다 (5-D4). 후처리 off이면 기존 `CopyPass`(multipass) 또는 직접 그리기 경로로 폴백합니다.

ScenePass는 **다중 간접 → GPU 컬링 → 간접 → 다중 드로우 → 인스턴스 → 일반** 순서의 경로 우선순위로 드로우를 기록합니다 (5-C4~C6). 경로 선택 조건은 [passes/scene-pass.md](passes/scene-pass.md) §1에 있습니다.
자세한 패스 순서는 [rendering.md](rendering.md)와 [NXT Engine 아키텍처](../01-overview/architecture.md)에 있습니다.
그래프 내부는 [render-graph.md](render-graph.md), 배칭과 업로드는 [batching-instancing.md](batching-instancing.md), 패스별 동작은 [passes/](passes/), 비동기 로딩은 [async-asset-loading.md](async-asset-loading.md), 입력은 [camera-and-input.md](camera-and-input.md)에 이어집니다.
