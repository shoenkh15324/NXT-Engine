#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <nxt/assets/dataset/data_parameter.hpp>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_dataset.hpp>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event.hpp>
#include <nxt/core/event/event_queue.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/asset_loader.hpp>
#include <nxt/engine/features/render_features.hpp>
#include <nxt/engine/frame/frame_loop.hpp>
#include <nxt/engine/scene/light.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/platform/window/window.hpp>
#include <nxt/renderer/camera/camera.hpp>
#include <nxt/renderer/camera/camera_controller.hpp>
#include <nxt/renderer/passes/volumetric/transfer_function_model.hpp>
#include <nxt/renderer/renderer.hpp>
#include <nxt/ui/ui_backend.hpp>
#include <nxt/ui/ui_types.hpp>
#include <nxt/renderer/scene/batch_list.hpp>
#include <nxt/renderer/scene/draw_list.hpp>
#include <nxt/renderer/world/world.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nxt::engine {

namespace rhi = ::nxt::graphics::rhi;
namespace jobs = ::nxt::core::jobs;
namespace event = ::nxt::core::event;
namespace assets = ::nxt::assets;

/**
 * @brief CPU·GPU 생존 자원과 씬 물체 수의 한 시점 스냅숏이다 (2-C5).
 *
 * 씬 전환·종료 스트레스가 "정리 완료 후 기준 상태로 돌아왔는가"를 확인하는
 * 데 쓴다. 값은 모두 읽기 전용 관측치이며 자원을 소유하지 않는다.
 */
struct ResourceSnapshot {
    /// @brief 살아 있는 CPU 메시 요청 수이다.
    std::size_t liveMeshRequests{0};

    /// @brief CPU 데이터가 준비된 메시 수이다.
    std::size_t cpuReadyMeshes{0};

    /// @brief CPU 메시 데이터 바이트 수이다.
    std::uint64_t meshCpuBytes{0};

    /// @brief 살아 있는 CPU 텍스처 요청 수이다.
    std::size_t liveTextureRequests{0};

    /// @brief CPU 데이터가 준비된 이미지 수이다.
    std::size_t cpuReadyTextures{0};

    /// @brief CPU 이미지 데이터 바이트 수이다.
    std::uint64_t textureCpuBytes{0};

    /// @brief 살아 있는 CPU 데이터셋 요청 수이다 (6-C1).
    std::size_t liveDatasetRequests{0};

    /// @brief CPU 샘플이 준비된 데이터셋 수이다 (6-C1).
    std::size_t cpuReadyDatasets{0};

    /// @brief CPU 데이터셋 샘플 바이트 수이다 (6-C1).
    std::uint64_t datasetCpuBytes{0};

    /// @brief GPU 레지스트리가 소유한 메시 수이다.
    std::size_t gpuMeshes{0};

    /// @brief GPU 메시 버퍼 바이트 수이다.
    std::uint64_t gpuMeshBytes{0};

    /// @brief GPU 레지스트리가 소유한 텍스처 수이다.
    std::size_t gpuTextures{0};

    /// @brief 아직 채워지지 않은 GPU 텍스처 예약 슬롯 수이다.
    std::size_t reservedGpuTextures{0};

    /// @brief GPU 텍스처 바이트 수이다.
    std::uint64_t gpuTextureBytes{0};

    /// @brief 논리 씬 물체 수이다.
    std::size_t sceneObjects{0};

    /// @brief 렌더 월드 물체 수이다.
    std::size_t worldObjects{0};

    /// @brief 프레임 그래프 transient 캐시 바이트이다 (4-D5).
    std::uint64_t transientBytes{0};

    /// @brief 프레임 공통·텍스처 descriptor 누적 갱신 수이다 (4-D5).
    std::size_t descriptorUpdates{0};

    /// @brief 씬 패스가 보유한 파이프라인 수이다 (4-D5).
    std::size_t pipelineCount{0};

    /// @brief 마지막 프레임 기록 중 만든 파이프라인 수이다 (4-D5).
    std::size_t pipelineCreations{0};

    /// @brief 그림자 맵 한 변의 픽셀 수이다 (4-D5).
    std::uint32_t shadowResolution{0};

    /// @brief 그림자 맵 메모리 바이트이다 (4-D5).
    std::uint64_t shadowMemoryBytes{0};

    /// @brief 살아 있는 인스턴스 슬롯 버퍼 수이다 (4-D5).
    std::size_t instanceBufferCount{0};

    /// @brief 인스턴스 슬롯 버퍼 전체 바이트이다 (4-D5).
    std::uint64_t instanceBufferBytes{0};

    /// @brief 인스턴스 슬롯 버퍼를 할당한 누적 횟수이다 (4-D5).
    std::uint64_t instanceAllocationCount{0};

    /// @brief 현재 살아 있는 간접·GPU 컬링 버퍼 수이다 (5-C6).
    std::size_t indirectBufferCount{0};

    /// @brief 현재 살아 있는 간접·GPU 컬링 버퍼의 총 바이트이다 (5-C6).
    std::uint64_t indirectBufferBytes{0};

    /// @brief 간접·GPU 컬링 버퍼를 할당한 누적 횟수이다 (5-C6).
    std::uint64_t indirectAllocationCount{0};

    /// @brief bindless descriptor를 누적 발급한 횟수이다 (5-D6).
    std::uint64_t bindlessAllocations{0};

    /// @brief bindless 힙을 재할당한 누적 횟수이다 (5-D6).
    std::uint64_t bindlessReallocations{0};

    /// @brief bindless 힙과 재질 uniform이 차지하는 CPU 메모리 바이트이다 (5-D6).
    std::uint64_t bindlessMemoryBytes{0};

    /// @brief persistent IBL 자원(irradiance·prefiltered·BRDF LUT)의 GPU 바이트이다 (5-D6).
    std::uint64_t iblMemoryBytes{0};

    /// @brief 후처리 transient 버퍼(hdrScene·bloom)의 예상 GPU 바이트이다 (5-D6).
    std::uint64_t postprocessMemoryBytes{0};

    /// @brief 입자 버퍼와 볼륨 밀도 이미지의 예상 GPU 바이트이다 (6-A4).
    std::uint64_t particleMemoryBytes{0};

    /// @brief 정적 볼륨 텍스처와 전송 함수 LUT의 예상 GPU 바이트이다 (6-B4).
    std::uint64_t volumeMemoryBytes{0};
};

/**
 * @brief 벤치마크 한 번의 결과이다 (3-D2).
 *
 * 로그와 JSON 리포트가 같은 값을 쓰도록 runBenchmark()가 돌려준다. 값은 모두
 * 읽기 전용 관측치이다.
 */
struct BenchmarkResult {
    /// @brief 창이 닫혀 예정 프레임보다 일찍 끝났는지 여부이다.
    bool windowClosed{false};

    /// @brief 적용한 워밍업 프레임 수이다.
    std::size_t warmupFrames{0};

    /// @brief 프레임 지표 요약이다.
    FrameSummary summary{};

    /// @brief 마지막 측정 프레임의 그래프·재질 바인딩·파이프라인 통계이다 (3-D2, 4-B2, 4-B4).
    renderer::Renderer::GraphStats graphStats{};

    /// @brief 로딩·업로드 누적 총계이다.
    AssetLoader::AssetTotals assetTotals{};

    /// @brief 마지막 데이터셋 요청의 최종 상태 스냅숏이다 (6-C2).
    assets::dataset::DatasetStatus dataset{};

    /// @brief 마지막 데이터셋 요청의 단계별 시간이다 (6-C4).
    AssetLoader::DatasetTiming datasetTiming{};

    /// @brief 실행 종료 시점의 중립 데이터·시각화 파라미터 스냅숏이다 (6-C5).
    assets::dataset::DataParameterState dataParameters{};

    /// @brief 활성 전송 함수(tf) 모델 스냅숏이다 (6-C3).
    renderer::TransferFunctionModel transferFunction{};

    /// @brief 활성 전송 함수 모델의 직렬화 해시이다 (6-C3).
    std::uint64_t transferFunctionHash{0};

    /// @brief 활성 전송 함수 프리셋 키이다. 커스텀 모델이면 `custom`이다 (6-C3).
    std::string transferFunctionKey{};

    /// @brief 벤치마크 종료 시점에 TF LUT 업로드가 남아 있는지 여부이다 (6-C3).
    bool transferFunctionUploadPending{false};

    /// @brief 진행 중이거나 완료한 TF LUT 업로드 바이트이다 (6-C3).
    std::uint64_t transferFunctionUploadedBytes{0};

    /// @brief TF LUT 업로드 전체 바이트이다 (6-C3).
    std::uint64_t transferFunctionUploadTotalBytes{0};

    /// @brief 실행 중 최대 CPU 바이트(메시+텍스처)이다.
    std::uint64_t peakCpuBytes{0};

    /// @brief 실행 중 최대 GPU 바이트(메시+텍스처)이다.
    std::uint64_t peakGpuBytes{0};

    /// @brief 실행 중 최대 데이터셋 CPU 샘플 바이트이다 (6-C4).
    std::uint64_t peakDatasetCpuBytes{0};

    /// @brief 실행 중 최대 볼륨 텍스처·전송 함수 LUT GPU 바이트이다 (6-C4).
    std::uint64_t peakVolumeMemoryBytes{0};

    /// @brief 실행 중 최대 메시 수이다.
    std::size_t peakMeshes{0};

    /// @brief 실행 중 최대 텍스처 수이다.
    std::size_t peakTextures{0};

    /// @brief 실행 중 최대 예약 텍스처 슬롯 수이다.
    std::size_t peakReservedTextures{0};

    /// @brief 실행 중 최대 논리 씬 물체 수이다.
    std::size_t peakSceneObjects{0};

    /// @brief 실행 중 최대 렌더 월드 물체 수이다.
    std::size_t peakWorldObjects{0};

    /// @brief 측정 구간 벽시계 시간(초)이다.
    double wallSeconds{0.0};

    /// @brief 측정 구간 fps이다.
    double fps{0.0};

    /// @brief cpu p50의 역수이다.
    double fpsUpper{0.0};
};

/**
 * @brief Engine을 만들 때 필요한 설정이다.
 *
 * 모든 필드에 기본값이 있으므로 앱은 자기가 바꾸는 값만 지정한다. 셰이더 배열은
 * create()가 끝날 때까지만 유효하면 된다 — 파이프라인을 만드는 동안만 읽는다.
 *
 * @note title · appName은 create() 호출 중 유효하면 충분하다. 백엔드와 instance가
 *       생성 시 복사한다.
 */
struct EngineDesc {
    /// @brief GPU 드라이버에 알릴 앱 이름이다. InstanceDesc::appName이 된다.
    std::string_view appName{"NXT Engine"};

    /// @brief 창 설정이다. 제목과 처음 크기를 정한다.
    platform::window::WindowDesc window{};

    /// @brief 버텍스 단계 SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 프래그먼트 단계 SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> fragmentShader;

    /// @brief 인스턴스 드로우용 버텍스 단계 SPIR-V 워드 배열이다 (4-D3).
    std::span<const std::uint32_t> instancedVertexShader;

    /// @brief bindless 다중 간접 draw용 셰이더 워드 배열이다 (5-C5).
    std::span<const std::uint32_t> indirectVertexShader;
    std::span<const std::uint32_t> indirectFragmentShader;

    /// @brief bindless=false일 때 쓰는 per-texture 씬 셰이더 워드 배열이다 (5-A4).
    std::span<const std::uint32_t> perTextureVertexShader;
    std::span<const std::uint32_t> perTextureFragmentShader;
    std::span<const std::uint32_t> perTextureInstancedVertexShader;

    /// @brief bindless=false 다중 간접 draw용 셰이더 워드 배열이다 (5-C5).
    std::span<const std::uint32_t> perTextureIndirectVertexShader;
    std::span<const std::uint32_t> perTextureIndirectFragmentShader;

    /// @brief 스카이 버텍스 단계 SPIR-V 워드 배열이다 (4-A5).
    std::span<const std::uint32_t> skyVertexShader;

    /// @brief 스카이 프래그먼트 단계 SPIR-V 워드 배열이다 (4-A5).
    std::span<const std::uint32_t> skyFragmentShader;

    /// @brief pre-filtered cubemap 스카이 프래그먼트 SPIR-V 워드 배열이다 (5-D1).
    std::span<const std::uint32_t> skyCubemapFragmentShader;

    /// @brief 그리드 버텍스 단계 SPIR-V 워드 배열이다 (4-A5).
    std::span<const std::uint32_t> gridVertexShader;

    /// @brief 그리드 프래그먼트 단계 SPIR-V 워드 배열이다 (4-A5).
    std::span<const std::uint32_t> gridFragmentShader;

    /// @brief 그림자 깊이 패스 버텍스 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowVertexShader;

    /// @brief 그림자 깊이 패스 프래그먼트 셰이더 SPIR-V 워드 배열이다 (4-C1).
    std::span<const std::uint32_t> shadowFragmentShader;

    /// @brief GPU 간접 인수 작성용 compute 셰이더 SPIR-V이다.
    std::span<const std::uint32_t> indirectComputeShader;

    /// @brief compute 후처리 gain 패스의 SPIR-V 워드 배열이다 (5-C3).
    std::span<const std::uint32_t> postProcessComputeShader;

    /// @brief GPU 컬링·간접 인수 compute 셰이더 SPIR-V 워드 배열이다 (5-C4).
    std::span<const std::uint32_t> indirectCullComputeShader;

    /// @brief IBL irradiance 큐브맵 적분 compute 셰이더 SPIR-V이다 (5-D3).
    std::span<const std::uint32_t> iblIrradianceComputeShader;

    /// @brief IBL pre-filtered 큐브맵 적분 compute 셰이더 SPIR-V이다 (5-D3).
    std::span<const std::uint32_t> iblPrefilterComputeShader;

    /// @brief IBL BRDF LUT 적분 compute 셰이더 SPIR-V이다 (5-D3).
    std::span<const std::uint32_t> iblBrdfComputeShader;

    /// @brief 입자 위치·속도 갱신 compute 셰이더 SPIR-V이다 (6-A1).
    std::span<const std::uint32_t> particleUpdateComputeShader;

    /// @brief 볼륨 밀도 갱신 compute 셰이더 SPIR-V이다 (6-A1).
    std::span<const std::uint32_t> volumeUpdateComputeShader;

    /// @brief compute 입자 위치를 소비하는 그래픽스 vertex 셰이더 SPIR-V이다 (6-A2).
    std::span<const std::uint32_t> particleRenderVertexShader;

    /// @brief compute 볼륨 밀도를 소비하는 그래픽스 fragment 셰이더 SPIR-V이다 (6-A2).
    std::span<const std::uint32_t> particleRenderFragmentShader;

    /// @brief postprocess fullscreen vertex 셰이더 SPIR-V이다 (5-D4).
    std::span<const std::uint32_t> postProcessVertexShader;

    /// @brief bloom bright 추출 fragment 셰이더 SPIR-V이다 (5-D4).
    std::span<const std::uint32_t> bloomExtractFragmentShader;

    /// @brief bloom blur fragment 셰이더 SPIR-V이다 (5-D4).
    std::span<const std::uint32_t> bloomBlurFragmentShader;

    /// @brief ACES tonemap·bloom 합성 fragment 셰이더 SPIR-V이다 (5-D4).
    std::span<const std::uint32_t> tonemapFragmentShader;

    /// @brief 볼륨 텍스처 샘플링 검증 compute 셰이더 SPIR-V이다 (6-B1).
    std::span<const std::uint32_t> volumeSampleComputeShader;

    /// @brief 볼륨 레이 마칭 fragment 셰이더 SPIR-V이다 (6-B2). vertex는 postProcessVertexShader를 재사용한다.
    std::span<const std::uint32_t> volumeRayMarchFragmentShader;

    /// @brief UI 버텍스 셰이더 SPIR-V 워드 배열이다 (7-A0).
    std::span<const std::uint32_t> uiVertexShader;

    /// @brief UI 프래그먼트 셰이더 SPIR-V 워드 배열이다 (7-A0).
    std::span<const std::uint32_t> uiFragmentShader;

    /// @brief 컬링 잡을 실행할 worker 수이다. 0이면 hardware_concurrency()를 쓴다.
    std::size_t workerCount = 0;

    /// @brief glTF 경로의 기준 디렉터리이다.
    std::filesystem::path contentRoot{"content"};

    /// @brief 로딩 전용 worker 수이다. 0이면 1로 본다. 프레임 worker와 분리된다.
    std::size_t loadWorkerCount = 1;

    /// @brief 화면 제시 방식이다. Fifo는 vsync로 프레임을 주사율에 묶는다.
    ///
    /// 기준선 측정에서 프레임 pacing을 없애려면 Immediate나 Mailbox를 넘긴다.
    /// 지원하지 않는 모드는 백엔드가 Fifo로 되돌리고 WARN을 남긴다
    /// (vulkan_swapchain.cpp의 choosePresentMode).
    rhi::PresentMode presentMode = rhi::PresentMode::Fifo;

    /// @brief 입력 이동 속도이다. 월드 단위/초 (3-A5).
    float cameraMoveSpeed = renderer::CameraController::kDefaultMoveSpeed;

    /// @brief 마우스 회전 감도이다. 라디안/논리 픽셀 (3-A5).
    float cameraLookSensitivity = renderer::CameraController::kDefaultLookSensitivity;

    /// @brief 측정 스위치 묶음이다 (3-D0-1).
    RenderFeatures features{};

    /// @brief 프레임당 GPU 업로드 바이트 예산이다. 0이면 기본값(16MiB)을 쓴다.
    std::uint64_t uploadBytesPerFrame = 0;

    /// @brief 프레임당 전송 함수 LUT 업로드 바이트 예산이다 (6-C3).
    ///        0이면 기본값(kVolumeTransferLutBytes = 4096B, 한 프레임 완료)을 쓴다.
    std::uint64_t tfUploadBytesPerFrame = 0;

    /// @brief CLI·헤드리스가 적용할 중립 데이터·시각화 파라미터이다 (6-C5).
    ///        nullopt이면 RenderFeatures와 TF 기본값에서 초기 상태를 만든다.
    std::optional<assets::dataset::DataParameterState> dataParameters{};

    /// @brief UI 백엔드이다. nullptr이면 UI를 켜지 않는다 (7-A0).
    ui::UiBackend* uiBackend{nullptr};

    /// @brief UI 한글 폰트 경로이다. 비어 있으면 기본 폰트를 쓴다 (7-A0).
    std::string uiFontPath{};
};

/**
 * @brief 서브시스템을 조립하고 소유하며, 프레임을 순회한다.
 *
 * 창 → instance → surface → device → swapchain → renderer → frame loop 순서로 만들고
 * 정확히 그 역순으로 파괴한다 (frame.md §9). acquire · record · submit · present 중
 * "언제"를 정하는 것이 이 클래스의 책임이다 (frame.md §2). 무엇을 그리는지는
 * renderer가, 어떻게 제출하는지는 nxt_graphics가 안다.
 *
 * 앱(main)은 로깅을 세우고, 셰이더를 읽어 EngineDesc에 넣고, run()을 부른다. 앱이
 * GPU 핸들이나 동기화 객체를 직접 만질 일은 없다.
 *
 * @note create()로만 만든다. 창 생성만 복구 가능한 실패라 create()가 nullptr로
 *       알리고, 나머지 조립은 실패하면 assert로 멈춘다 (rhi의 다른 create와 같다).
 * @note Thread safety: thread-safe하지 않다. 주 스레드에서만 쓴다. 창 이벤트와
 *       프레임 기록이 같은 스레드에 있어야 한다. 단, publishEvent()는 MPSC 큐에
 *       넣기만 하므로 worker 스레드에서도 부를 수 있다.
 */
class Engine final {
public:
    /**
     * @brief 창과 GPU 서브시스템을 만들고 프레임 루프를 준비한다.
     *
     * @param[in] desc 창 · 앱 이름 · 셰이더 설정.
     * @return 조립된 엔진. 창을 만들지 못하면 nullptr이고 원인은 로그에 남는다.
     */
    [[nodiscard]]
    static std::unique_ptr<Engine> create(const EngineDesc& desc);

    /**
     * @brief 프레임 루프를 먼저 버리고 나머지를 역순으로 파괴한다.
     *
     * 프레임 루프의 소멸자가 fence 대기와 waitIdle을 마치므로, 그 뒤에 렌더러의
     * 버퍼를 버리는 순서가 보장된다 (frame.md §9).
     */
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine(Engine&&) = delete;
    Engine& operator=(Engine&&) = delete;

    /**
     * @brief 창이 닫힐 때까지 프레임을 반복한다.
     *
     * 프레임마다 이벤트를 처리하고, 최소화 상태면 쉬고, 창 크기와 swapchain 크기가
     * 다르면 재생성하고, 프레임 하나를 제출 · 제시한다. swapchain이 낡았다는
     * 결과를 받으면 그 자리에서 재생성하고 다음 프레임을 이어간다.
     *
     * @note 1초마다 프레임 요약(p50 · p95)을 남기고, 종료 시 한 번 더 남긴다.
     * @note cameraControl이 켜져 있으면 프레임마다 창 입력을 읽어 카메라에 반영한다 (3-A5).
     */
    void run();

    /**
     * @brief 정해진 프레임만 실행하고 종료 시 요약을 한 번만 남긴다 (1-D2).
     *
     * 앞 `warmupFrames`개 프레임은 버리고, 그 다음 `frames`개를 측정한다. 1초마다
     * 남기던 중간 요약은 찍지 않는다 — 로그 I/O가 측정 구간에 섞이지 않게 하기
     * 위해서다. 창이 닫히면 남은 프레임을 건너뛰고 그때까지의 결과를 남긴다.
     *
     * 리포트는 `benchmark:` 접두사를 단 여러 줄로 나간다. 첫 줄은 n · fps ·
     * throughput이고, 둘째 줄은 cpu · gpu · fence의 p50 · p95, 셋째 줄은 구간별
     * p50 · p95이다. 여기에 실행 중 최대 CPU/GPU 바이트와 요청·업로드 총계를
     * 덧붙인다 (2-D2). 설정 헤더는 앱이 실행 전에 남긴다.
     *
     * @param[in] warmupFrames   측정에서 제외할 앞 프레임 수.
     * @param[in] frames         측정할 프레임 수.
     * @param[in] onMeasuredFrame 측정 프레임을 하나 제시한 뒤 부를 콜백. 인자는
     *                           0부터 세는 측정 프레임 번호다. 비어 있으면 부르지
     *                           않는다. 콜백은 다음 프레임 전에 메인 스레드에서
     *                           실행되며, 그 시간은 프레임 CPU 표본에 섞이지 않는다.
     *
     * @note 메인 스레드에서만 부른다. run()과 함께 부르지 않는다.
     */
    [[nodiscard]]
    BenchmarkResult runBenchmark(std::size_t warmupFrames, std::size_t frames,
                                 const std::function<void(std::size_t)>& onMeasuredFrame = {});

    /**
     * @brief 제시된 프레임을 정해진 수만큼 진행한다 (2-C5).
     *
     * 벤치마크 리포트 없이 로딩·업로드·지연 파괴를 진행시키는 스트레스 경로가
     * 쓴다. 창이 닫히면 남은 프레임을 건너뛴다.
     *
     * @param[in] frames 진행할 제시 프레임 수.
     * @return 실제로 제시한 프레임 수. 창이 닫혔으면 그보다 작다.
     *
     * @note 메인 스레드에서만 부른다. run()/runBenchmark()와 섞어 쓰지 않는다.
     */
    std::size_t runFrames(std::size_t frames);

    /**
     * @brief 제시 프레임 번호(0부터 셈)에 캡처를 예약한다 (3-D0-2).
     *
     * @param[in] presentedFrame 제시 완료로 센 프레임 번호. run() 시작부터 센다.
     */
    void requestCaptureAt(std::size_t presentedFrame) noexcept;

    /**
     * @brief 예약한 캡처를 꺼낸다. 아직 오지 않았으면 nullopt이다 (3-D0-2).
     *
     * @note run()/runBenchmark()가 끝난 뒤, Engine을 파괴하기 전에 부른다.
     */
    [[nodiscard]]
    std::optional<CapturedFrame> takeCapturedFrame();

    /**
     * @brief CPU·GPU 생존 자원과 씬 물체 수를 한 번에 읽는다.
     *
     * 씬 전환·종료 뒤 기준선 복귀를 확인하는 진단용이다 (2-C5).
     */
    [[nodiscard]]
    ResourceSnapshot resourceSnapshot() const noexcept;

    /**
     * @brief 씬을 채울 때 쓰는 렌더 월드를 반환한다.
     *
     * 앱은 run() 전에 이 객체에 오브젝트를 더한다. World는 프레임을 넘어 사는
     * 지속 상태이고, 프레임 임시 상태는 FrameContext가 든다 (scene_world.md §5).
     */
    [[nodiscard]]
    renderer::World& world() noexcept;

    /**
     * @brief 카메라를 반환한다. 앱이 run() 전에 이동·회전·줌을 적용한다 (3-A2).
     *
     * 엔진이 리사이즈 때 aspect를 갱신하고, 프레임 루프가 매 프레임 뷰·투영
     * 행렬과 프러스텀을 계산하므로, 여기서 바꾼 값은 다음 프레임에 그대로 반영된다.
     * view 행렬을 캐시하지 않으므로 별도의 갱신 호출이 필요 없다.
     *
     * @note run() 도중에 바꾸려면 메인 스레드에서 프레임 사이에 호출한다.
     *       cameraControl이 켜져 있으면 Engine도 같은 카메라를 갱신하므로,
     *       앱이 같은 프레임에 동시에 바꾸지 않는다.
     */
    [[nodiscard]]
    renderer::Camera& camera() noexcept;

    /**
     * @brief 논리 씬을 반환한다. 읽기 전용이다.
     * 물체 추가는 addObject()나 requestMesh()로 한다. Scene은 GPU 핸들을
     * 보관하지 않는다.
     */
    [[nodiscard]]
    const Scene& scene() const noexcept;

    /**
     * @brief 좌클릭 피킹으로 선택된 월드 오브젝트 인덱스를 반환한다.
     *
     * 인덱스는 renderer::World::objects() 기준이다. 선택이 없으면 std::nullopt다.
     * 씬을 언로드하면 함께 지워진다. 하이라이트 표시는 후속 GUI 단계에서 붙인다.
     */
    [[nodiscard]]
    std::optional<std::size_t> selectedObject() const noexcept;

    /**
     * @brief 현재 논리 씬을 언로드하고 씬 전용 CPU 자산을 해제한다.
     *
     * unload 순서는 다음과 같다:
     *  1. World에서 모든 SceneProxy를 제거한다 (draw 대상에서 제외).
     *  2. Scene에서 모든 SceneObject를 제거한다.
     *  3. 씬이 사라졌으므로 미완료 메시·씬 소유 텍스처 로딩을 취소한다.
     *  4. Scene이 소유한 CPU 자산(mesh·texture)을 AssetManager에서 해제한다.
     *     공유 자원(App 소유)은 건드리지 않는다.
     *  5. 씬 소유 GPU 자원을 마지막 사용 프레임 뒤로 미뤄 파괴한다 (2-C4).
     *     이 메서드 호출 후에는 해당 씬의 SceneObject·SceneProxy를 참조해서는
     *     안 된다.
     *
     * @return 해제된 CPU 자산 수.
     */
    [[nodiscard]]
    std::size_t unloadScene() noexcept;

    /**
     * @brief GPU 업로드가 필요 없는 논리 물체를 즉시 씬과 World에 추가한다.
     *
     * Phase 1의 클립 공간 단위 삼각형처럼 CPU 자산 요청이 없는 물체에 쓴다.
     * SceneObject::mesh가 유효하면 거부한다. 메시가 있는 물체는 requestMesh()를
     * 써야 한다.
     *
     * @param[in] object 추가할 논리 물체. localBounds는 메시가 없을 때만 쓰인다.
     */
    void addObject(SceneObject object);

    /**
     * @brief 이벤트를 큐에 넣는다. worker 스레드에서도 부를 수 있다.
     *
     * 큐가 가득 차면 false를 돌려주고 이벤트를 버린다. 버린 수는 프레임 요약의
     * events dropped로 드러난다.
     *
     * @param[in] event 넣을 이벤트. 값으로 복사된다.
     * @return 넣었으면 true, 가득 차서 넣지 못했으면 false.
     *
     * @note 이 메서드만 다른 스레드에서 불러도 된다. 나머지 Engine API는 메인
     *       스레드 전용이다.
     */
    [[nodiscard]]
    bool publishEvent(const event::Event& event) noexcept;

    /**
     * @brief 타입 T의 이벤트 핸들러를 등록한다.
     *
     * run() 전에 등록한다. 핸들러는 메인 스레드에서 프레임 경계에 호출된다.
     *
     * @param[in] handler T를 받는 호출 가능 객체.
     * @return 등록했으면 true. 이미 등록된 타입이면 false.
     */
    template <event::EventPayloadType T, typename F>
    bool addEventHandler(F&& handler) {
        return eventDispatcher_.addHandler<T>(std::forward<F>(handler));
    }

    /**
     * @brief CPU 구간 계측을 런타임에 켜고 끈다.
     *
     * 이 호출은 프레임 루프의 Profiler로 전달된다. 끄면 NXT_PROFILE_SCOPE가 시각을
     * 읽지 않으므로 계측 비용이 사라진다. 로그의 `frame:` 줄에 현재 값이 `profiler=`로
     * 함께 나오므로, ON/OFF 로그를 구분해 1-D 리포트에 그대로 쓸 수 있다.
     *
     * @param[in] enabled true면 계측을 켠다.
     *
     * @note 메인 스레드에서만 부른다. 다음 프레임부터 반영된다.
     */
    void setProfilerEnabled(bool enabled) noexcept;

    /// @brief CPU 구간 계측이 켜져 있는지 반환한다.
    [[nodiscard]]
    bool profilerEnabled() const noexcept;

    /**
     * @brief 실제로 만든 worker 수를 반환한다.
     *
     * EngineDesc::workerCount가 0(자동)이었을 때 적용된 값이다. 벤치마크 헤더가
     * "workers=auto"가 아니라 실제 값을 기록하게 한다.
     */
    [[nodiscard]]
    std::size_t workerCount() const noexcept;

    /**
     * @brief 시작 시 조회한 디바이스 기능 판정을 반환한다 (5-A0).
     *
     * 시작 로그·벤치마크 리포트·--feature-report가 같은 값을 쓰도록 Engine이
     * 디바이스의 캐시된 판정을 그대로 노출한다.
     */
    [[nodiscard]]
    const rhi::DeviceFeatures& deviceFeatures() const noexcept;

    /**
     * @brief CPU 메시를 업로드하고 GPU Mesh 핸들을 반환한다. 첫 프레임 전에 부른다.
     *
     * @param[in] data 올릴 CPU 정점·인덱스 배열.
     * @return 등록된 GPU Mesh 핸들. 실패하면 무효 핸들.
     */
    [[nodiscard]]
    renderer::MeshHandle createMesh(const renderer::MeshUploadData& data);

    /**
     * @brief CPU 재질 서술을 등록하고 핸들을 반환한다.
     *
     * baseColorTexture에는 requestTexture()가 돌려준 CPU 핸들을 넣는다.
     * 무효 핸들이면 단색으로 그린다. metallic·roughness는 값만 운반하며
     * 라이팅에 쓰는 것은 4-B3이다.
     *
     * @param[in] desc 재질 서술.
     * @return 등록된 핸들. 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    assets::MaterialHandle createMaterial(assets::MaterialDesc desc);

    /**
     * @brief 재질을 해제한다.
     * @return 해제했으면 true.
     */
    bool destroyMaterial(assets::MaterialHandle handle) noexcept;

    /**
     * @brief glTF의 base color 이미지를 비동기로 요청하고 CPU 핸들을 반환한다.
     *
     * 반환값은 assets CPU 핸들이다. GPU 핸들은 Engine이 내부에서 예약하고,
     * SceneObject::texture로 넘긴 뒤 requestMesh()/addObject()가 SceneProxy를
     * 만들 때 한 번 변환한다. 앱은 GPU 핸들을 직접 보관하지 않는다.
     *
     * 업로드가 끝나기 전에는 SceneProxy가 1x1 흰색 fallback을 쓰고, 완료된 다음
     * 프레임부터 실제 텍스처를 샘플링한다. 디코딩·업로드가 실패하면 예약 슬롯이
     * 파괴되어 단색 fallback을 유지한다.
     *
     * @param[in] path contentRoot 기준 glTF 경로.
     * @return CPU 이미지 요청 핸들. 요청이 거부되면 무효 핸들.
     */
    [[nodiscard]]
    assets::TextureHandle requestTexture(std::string path,
                                         assets::AssetOwnership ownership = assets::AssetOwnership::App);

    /**
     * @brief 과학 데이터셋 파일을 비동기로 요청하고 상태 식별자를 반환한다 (6-C1·6-C2).
     *
     * 파싱은 로딩 worker가 하고 완료 이벤트는 프레임 경계에서 반영된다. 이어서
     * CPU 데이터를 프레임 예산 안에서 GPU 볼륨 텍스처로 업로드하고 Ready가 되면
     * 활성 볼륨을 원자적으로 교체한다. 교체 중에는 이전 활성 볼륨을 유지하며,
     * 준비 전에는 초기 대체 볼륨이 보인다. 씬 세대와 무관한 공유 자산이다.
     *
     * @param[in] path 데이터셋 파일 경로(.raw 또는 .csv).
     * @return 데이터셋 요청 식별자. 로더가 바쁘면 Failed 상태의 식별자이다.
     */
    [[nodiscard]]
    assets::dataset::DatasetId requestDataset(std::string path);

    /// @brief 지정한 요청의 상태·진행률·바이트·오류 스냅숏을 반환한다 (6-C2).
    [[nodiscard]]
    assets::dataset::DatasetStatus datasetStatus(assets::dataset::DatasetId id) const noexcept;

    /// @brief 마지막 요청의 상태 스냅숏을 반환한다.
    [[nodiscard]]
    assets::dataset::DatasetStatus latestDatasetStatus() const noexcept;

    /// @brief 마지막 데이터셋 요청의 단계별 시간을 반환한다 (6-C4).
    [[nodiscard]]
    const AssetLoader::DatasetTiming& lastDatasetTiming() const noexcept;

    /// @brief 현재 활성(Ready) 데이터셋의 상태 스냅숏을 반환한다.
    [[nodiscard]]
    assets::dataset::DatasetStatus activeDatasetStatus() const noexcept;

    /// @brief 진행 중인 데이터셋 요청을 취소한다. 활성 볼륨은 유지한다.
    bool cancelDataset(assets::dataset::DatasetId id) noexcept;

    // --- 6-C5: 중립 데이터·시각화 파라미터 provider ---

    /// @brief 7-A7 PropertyRegistry가 소비할 중립 provider 어댑터이다.
    [[nodiscard]]
    assets::dataset::DataParameterProvider& dataParameterProvider() noexcept;

    [[nodiscard]]
    const assets::dataset::DataParameterProvider& dataParameterProvider() const noexcept;

    /// @brief 현재 파라미터 상태 스냅숏을 반환한다.
    [[nodiscard]]
    assets::dataset::DataParameterState dataParameterState() const;

    /// @brief id로 파라미터 값을 검증·적용한다. 실패하면 상태를 바꾸지 않는다.
    [[nodiscard]]
    assets::dataset::DataParameterError setDataParameter(assets::dataset::DataParameterId id,
                                                         const assets::dataset::DataParameterValue& value);

    /// @brief 직렬화 키로 파라미터 값을 검증·적용한다.
    [[nodiscard]]
    assets::dataset::DataParameterError setDataParameter(std::string_view key,
                                                         const assets::dataset::DataParameterValue& value);

    /**
     * @brief 전송 함수(tf) 모델을 검증하고 프레임 예산 LUT 업로드를 예약한다 (6-C3).
     *
     * 잘못된 제어점·범위·LUT 해상도는 검증 오류로 거부하고 현재 활성 모델을
     * 유지한다. 유효하면 진행 중인 TF 업로드를 교체하고, LUT 생성·업로드가
     * 완료되는 프레임에 활성 모델을 원자적으로 바꾼다.
     */
    [[nodiscard]]
    renderer::TransferFunctionError setTransferFunction(const renderer::TransferFunctionModel& model);

    /// @brief 프리셋으로 전송 함수 모델을 예약한다.
    [[nodiscard]]
    renderer::TransferFunctionError setTransferFunctionPreset(renderer::TransferFunctionPreset preset);

    /// @brief 현재 활성 전송 함수 모델이다 (업로드 완료 기준).
    [[nodiscard]]
    const renderer::TransferFunctionModel& transferFunction() const noexcept {
        return activeTransferModel_;
    }

    /// @brief 활성 전송 함수 모델의 직렬화 해시이다.
    [[nodiscard]]
    std::uint64_t transferFunctionHash() const noexcept {
        return activeTransferHash_;
    }

    /// @brief 활성 전송 함수 프리셋 키이다. 커스텀 모델이면 `custom`이다.
    [[nodiscard]]
    const std::string& transferFunctionKey() const noexcept {
        return activeTransferKey_;
    }

    /// @brief TF LUT 업로드가 진행 중인지 반환한다.
    [[nodiscard]]
    bool transferFunctionUploadPending() const noexcept {
        return pendingTransferFunction_.has_value();
    }

    /// @brief 진행 중인 TF LUT 업로드의 올린 바이트 수이다.
    [[nodiscard]]
    std::uint64_t transferFunctionUploadedBytes() const noexcept;

    /// @brief 진행 중인 TF LUT 업로드의 전체 바이트 수이다.
    [[nodiscard]]
    std::uint64_t transferFunctionUploadTotalBytes() const noexcept;

    /**
     * @brief glTF 메시를 비동기로 요청한다. 첫 프레임 전에 부른다.
     *
     * 파싱은 로딩 전용 worker가 한다. 완료 이벤트는 프레임 경계에서 소비되고,
     * CPU 준비 후 uploadBytesPerFrame·uploadsPerFrame 예산 안에서 GPU로 올린다.
     * GPU 게시가 끝난 SceneProxy만 World에 추가한다.
     *
     * @param[in] path      contentRoot 기준 상대 경로.
     * @param[in] placement 논리 물체의 transform·color·texture·material·space이다.
     *                      mesh·localBounds는 무시하고 로딩 결과로 채운다.
     *                      transform에는 로딩된 노드 변환이 앞에 곱해진다.
     * @return CPU 메시 요청 핸들. 거부되면 무효 핸들.
     *
     * @note 반환된 핸들은 GPU 게시 직후 stale이 된다. CPU 사본은 게시 후
     *       해제되고 GPU 자원은 Renderer가 소유한다.
     * @note 같은 텍스처를 붙이려면 requestTexture()를 먼저 호출해야 한다.
     *       재질을 붙이려면 createMaterial()로 만든 핸들을 material에 넣는다.
     * @note 메인 스레드에서만 부른다.
     */
    [[nodiscard]]
    assets::MeshHandle requestMesh(std::string path, SceneObject placement,
                                   assets::AssetOwnership ownership = assets::AssetOwnership::App);

    [[nodiscard]]
    uint32_t sceneGeneration() const noexcept {
        return sceneGeneration_;
    }

    /**
     * @brief 현재 씬을 업로드하고 새 씬을 준비한다.
     *
     * @return 증가된 씬 세대 값.
     */
    uint32_t switchScene() noexcept;

    /// @brief 현재 방향광을 반환한다. 읽기 전용이다.
    [[nodiscard]]
    const DirectionalLight& directionalLight() const noexcept;

    /**
     * @brief 방향광을 변경한다.
     *
     * 다음 프레임부터 반영된다.
     */
    void setDirectionalLight(const DirectionalLight& light) noexcept;

private:
    /**
     * @brief 이미 만든 창을 넘겨받아 나머지 서브시스템을 조립한다.
     *
     * 창 생성만 복구 가능한 실패이므로 create()가 그것을 처리하고, 여기서는
     * 실패할 수 없는 조립만 한다.
     *
     * @param[in] desc   셰이더와 앱 이름. 생성 중에만 읽는다.
     * @param[in] window create()가 만든 창. 이 객체가 소유한다.
     */
    Engine(const EngineDesc& desc, std::unique_ptr<platform::window::Window> window);

    /**
     * @brief pumpFrame()의 결과이다.
     *
     * run()은 WindowClosed만 보면 되지만, 벤치마크는 "제시된 프레임"만 세야 한다.
     * 최소화 · out-of-date로 건너뛴 반복은 측정 프레임이 아니다.
     */
    enum class PumpResult : std::uint8_t {
        /// @brief 프레임 하나를 제출 · 제시했다.
        Presented,

        /// @brief 이번 반복은 프레임을 제시하지 않았다. 다음 반복을 이어간다.
        Skipped,

        /// @brief 창이 닫혔다. 루프를 끝낸다.
        WindowClosed,
    };

    /**
     * @brief 프레임 하나를 실행한다.
     *
     * @return Presented면 프레임 하나를 제시했다. Skipped면 최소화 · out-of-date로
     *         건너뛰었고, WindowClosed면 창이 닫혔다.
     */
    [[nodiscard]]
    PumpResult pumpFrame();

    /// @brief 1/2/3/4/Home/R 단축키를 처리한다 (카메라 이동 입력과 분리, 4-A5, 6-B3).
    void handleEnvironmentKeys(const platform::input::InputState& state) noexcept;

    /// @brief 프레임 예산 안에서 예약된 TF LUT 생성·업로드를 진행한다 (6-C3).
    void pumpTransferFunctionUpload();

    /// @brief 검증된 TF 모델을 대기열에 넣고 진행 중인 TF 업로드를 교체한다.
    [[nodiscard]]
    renderer::TransferFunctionError queueTransferFunction(renderer::TransferFunctionModel model, std::string key);

    /// @brief 중립 DataParameter 변경을 엔진의 기존 적용 경로로 연결한다 (6-C5).
    [[nodiscard]]
    assets::dataset::DataParameterError applyDataParameter(assets::dataset::DataParameterId id,
                                                           const assets::dataset::DataParameterValue& value);

    /// @brief 엔진 상태 변경을 provider 스냅숏에 callback 없이 반영한다.
    void syncDataParameter(assets::dataset::DataParameterId id, const assets::dataset::DataParameterValue& value) noexcept;

    /**
     * @brief 이번 프레임의 환경 단축키와 카메라 입력을 렌더 직전에 반영한다.
     *
     * 입력 타이머 리셋을 포함한다. 카메라 컨트롤러가 없으면 환경 단축키만 처리한다.
     */
    void handleFrameInput(const platform::input::InputState& state);

    /**
     * @brief 스왑체인의 현재 extent로 카메라 종횡비를 갱신한다.
     *
     * 리사이즈로 swapchain을 다시 만든 직후에 부른다. Camera는 투영 행렬을
     * 캐시하지 않으므로 이 호출 뒤의 projection()·frustum()은 새 aspect를 쓴다.
     * 그릴 영역이 없으면 이전 aspect를 유지한다.
     */
    void updateCameraAspect() noexcept;

    /**
     * @brief 프레임 루프 콜백으로 이번 프레임의 컬링과 그리기를 기록한다.
     *
     * FrameLoop는 Engine이 소유하고 소멸자에서 가장 먼저 파괴되므로, 콜백이
     * 캡처한 `this`는 콜백이 불리는 동안 살아 있다.
     *
     * @return 이번 프레임에 기록한 draw call 수.
     */
    std::uint32_t recordFrame(rhi::CommandEncoder& encoder, const FrameTarget& target);

    /**
     * @brief 지금까지 모인 프레임 지표를 한 줄로 남기고 비운다.
     *
     * 1초마다 부르고, 종료 직전에도 한 번 부른다. 매 프레임 로그를 찍지 않는 이유는
     * 로그 I/O가 측정 대상에 섞이기 때문이다 (phase1.md §5.6).
     */
    void logFrameSummary();

    /// @brief 창을 소유한다. surface가 이 창의 핸들을 참조하므로 가장 나중에 파괴한다.
    std::unique_ptr<platform::window::Window> window_;

    /// @brief Vulkan instance를 소유한다. surface도 이 객체가 파괴한다.
    std::unique_ptr<rhi::Instance> instance_;

    /// @brief 창에 대응하는 surface이다. 값 핸들이며 instance가 파괴한다.
    rhi::Surface surface_{};

    /// @brief GPU 디바이스를 소유한다. 렌더러와 프레임 루프보다 오래 산다.
    std::unique_ptr<rhi::Device> device_;

    /// @brief swapchain을 소유한다. 프레임 루프가 이 객체를 빌려 쓴다.
    std::unique_ptr<rhi::Swapchain> swapchain_;

    /// @brief worker 스레드를  만드는 source이다. scheduler_보다 오래 산다.
    jobs::StdThreadSource threadSource_;

    /// @brief 컬링 잡을 실행하는 worker 풀이다. renderer_보다 오래 산다.
    jobs::Scheduler scheduler_;

    /// @brief 프레임 경계에서 이벤트를 처리할 핸들러 표이다.
    event::Dispatcher eventDispatcher_;

    /// @brief worker와 메인 스레드가 이벤트를 넣는 MPSC 큐이다.
    event::EventQueue eventQueue_;

    /// @brief 보고 구간에 처리한 이벤트 누적이다. logFrameSummary()가 비운다.
    event::EventFrameStats eventTotals_{};

    /// @brief 로딩·업로드 책임을 위임받은 애셋 로더이다.
    /// scene_ · renderer_ · world_ 참조를 생성자 본문에서 바인드하므로
    /// 멤버 선언 순서는 중요하지 않다 (unique_ptr는 null로 시작).
    std::unique_ptr<AssetLoader> assetLoader_;

    /// @brief renderer와 무관한 논리 씬이다. GPU 핸들을 보관하지 않는다.
    Scene scene_;

    /// @brief 씬을 기록하는 렌더러를 소유한다.
    std::unique_ptr<renderer::Renderer> renderer_;

    /// @brief 지속 상태인 렌더 월드이다. 앱이 run() 전에 채운다.
    renderer::World world_;

    /// @brief 이번 프레임에 그릴 visible 목록이다. 프레임 루프가 참조한다.
    renderer::DrawList drawList_;

    /// @brief 이번 프레임의 visible 목록으로 만든 배치 목록이다.
    renderer::BatchList batchList_;

    /// @brief 프레임마다 카메라 행렬을 다시 계산할지 여부이다 (3-A4)
    ///        false면 리사이즈 때도 aspect를 갱신하지 않는다 - 생성 시점 값이 측정 기준이다.
    bool cameraEnabled_{true};

    /// @brief 생성 시점에 확정한 렌더링 측정 스위치 묶음이다. recordFrame()이 읽는다.
    RenderFeatures features_{};

    /// @brief UI 백엔드이다. 앱이 소유하고 Engine보다 오래 살아야 한다 (7-A0).
    ui::UiBackend* uiBackend_{nullptr};

    /// @brief UI 백엔드가 만든 마지막 프레임 draw 데이터이다 (7-A0).
    ui::UiDrawData uiDrawData_{};

    /// @brief 컬링을 켤지 여부이다. 생성 시점에 확정한다.
    bool cullingEnabled_{true};

    /// @brief cameraEnabled가 false일 때 쓰는 생성 시점 뷰 행렬이다 (3-A4).
    math::Mat4 cachedView_{};

    /// @brief cameraEnabled가 false일 때 쓰는 생성 시점 투영 행렬이다 (3-A4).
    math::Mat4 cachedProjection_{};

    /// @brief cameraEnabled가 false일 때 쓰는 생성 시점 프러스텀이다 (3-A4).
    math::Frustum cachedFrustum_{};

    /// @brief 배치 변환을 적용할지 여부이다 (3-C4). false면 addObject와 메시 게시가
    ///        SceneObject::transform을 무시하고 노드 변환만 쓴다.
    bool transformEnabled_{true};

    /// @brief 4-A5/5-D1 환경 토글의 실행 중 상태이다. 시작값은 RenderFeatures에서 온다.
    renderer::SkyboxMode skyboxMode_{renderer::SkyboxMode::Cubemap};
    bool gridEnabled_{true};
    renderer::EnvironmentPreset environmentPreset_{renderer::EnvironmentPreset::Dark};
    float gridScale_{1.0f};

    /// @brief 6-B3 볼륨 전송 함수 순환의 실행 중 상태이다. 시작값은 RenderFeatures에서 온다.
    renderer::VolumeTransferPreset volumeTransferPreset_{renderer::VolumeTransferPreset::BlueRed};

    /// @brief 현재 활성 전송 함수 모델·키·해시와 예약 업로드 상태이다 (6-C3).
    struct PendingTransferFunction {
        renderer::TransferFunctionModel model{};
        std::uint64_t hash{0};
        std::string key{};
        std::uint64_t totalBytes{0};
        std::uint64_t uploadedBytes{0};
        bool uploadStarted{false};
        core::time::Timer requestTimer{};
        core::time::Timer uploadTimer{};
        std::vector<float> scratch{};
    };

    renderer::TransferFunctionModel activeTransferModel_{};
    std::uint64_t activeTransferHash_{0};
    std::string activeTransferKey_{};
    std::optional<PendingTransferFunction> pendingTransferFunction_{};
    std::uint64_t tfUploadBytesPerFrame_{renderer::kVolumeTransferLutBytes};

    /// @brief 중립 데이터·시각화 파라미터 provider와 적용 상태이다 (6-C5).
    std::unique_ptr<assets::dataset::DataParameterProvider> dataParameterProvider_;

    /// @brief 첫 pumpFrame에서 찍는 시작 카메라 자세이다. R 키 복귀처다.
    std::optional<renderer::CameraParameters> initialCamera_{};

    /// @brief 2-A5의 고정 카메라이다. 프레임 루프가 참조하므로 먼저 파괴하지 않는다.
    renderer::Camera camera_;

    /// @brief 3-A5 입력 컨트롤러이다. camera_를 참조하므로 camera_ 뒤에 선언한다.
    std::optional<renderer::CameraController> cameraController_;

    /// @brief 좌클릭 피킹으로 선택된 월드 오브젝트 인덱스. 씬 언로드 때 지운다.
    std::optional<std::size_t> selectedObject_{};

    /// @brief 입력 dt를 재는 타이머이다. 입력을 적용할 때마다 비운다.
    core::time::Timer inputTimer_;

    /// @brief 프레임 루프를 소유한다. 렌더러 · 월드 · 카메라를 참조로 잡으므로
    ///        그보다 먼저 파괴한다 (멤버 선언 순서).
    std::unique_ptr<FrameLoop> frameLoop_;

    /// @brief 현재 씬 세대. 씬 전환 시 증가한다.
    ///
    /// 0은 AsyncAssetLoader에서 "씬에 묶이지 않은 공유 자산"을 뜻하므로 실제
    /// 씬 세대는 1부터 센다 (2-C5).
    uint32_t sceneGeneration_{1};

    /// @brief 제시 완료로 센 프레임 수이다 (3-D0-2 캡처 번호용).
    std::size_t presentedFrames_{0};

    /// @brief 캡처할 제시 프레임 번호이다.
    std::optional<std::size_t> captureAtFrame_{};

    /// @brief 방향광이다. 프레임마다 FrameUniforms로 복사한다.
    DirectionalLight directionalLight_;

    /// @brief GPU 컬링 경로가 실제로 활성화되었는지 여부이다 (5-C4).
    bool gpuCullActive_{false};
};

} // namespace nxt::engine
