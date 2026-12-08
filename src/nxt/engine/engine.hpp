#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <nxt/assets/asset_manager.hpp>
#include <nxt/assets/async_asset_loader.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event.hpp>
#include <nxt/core/event/event_queue.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/frame_loop.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/platform/window/window.hpp>
#include <nxt/renderer/camera.hpp>
#include <nxt/renderer/draw_list.hpp>
#include <nxt/renderer/renderer.hpp>
#include <nxt/renderer/world/world.hpp>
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

    /// @brief 프러스텀 컬링을 켤지 여부이다. false면 모든 오브젝트를 그린다.
    bool culling = true;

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

    /// @brief CPU 구간 계측(Profiler)을 켤지 여부이다.
    ///
    /// 끄면 cull · record · submit 구간을 재지 않는다. 1-C5는 이 값만 바꾼 두 실행의
    /// cpu frame p50을 비교해 계측 오버헤드를 잰다. 기본값은 게이트 C에서 정한다.
    bool profiler = true;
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
     * p50 · p95이다. 설정 헤더는 앱이 실행 전에 남긴다.
     *
     * @param[in] warmupFrames 측정에서 제외할 앞 프레임 수.
     * @param[in] frames       측정할 프레임 수.
     *
     * @note 메인 스레드에서만 부른다. run()과 함께 부르지 않는다.
     */
    void runBenchmark(std::size_t warmupFrames, std::size_t frames);

    /**
     * @brief 씬을 채울 때 쓰는 렌더 월드를 반환한다.
     *
     * 앱은 run() 전에 이 객체에 오브젝트를 더한다. World는 프레임을 넘어 사는
     * 지속 상태이고, 프레임 임시 상태는 FrameContext가 든다 (scene_world.md §5).
     */
    [[nodiscard]]
    renderer::World& world() noexcept;

    /**
     * @brief 논리 씬을 반환한다. 읽기 전용이다.
     * 물체 추가는 addObject()나 requestMesh()로 한다. Scene은 GPU 핸들을
     * 보관하지 않는다.
     */
    [[nodiscard]]
    const Scene& scene() const noexcept;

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
     * @brief CPU 메시를 업로드하고 GPU Mesh 핸들을 반환한다. 첫 프레임 전에 부른다.
     *
     * @param[in] data 올릴 CPU 정점·인덱스 배열.
     * @return 등록된 GPU Mesh 핸들. 실패하면 무효 핸들.
     */
    [[nodiscard]]
    renderer::MeshHandle createMesh(const renderer::MeshUploadData& data);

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
    assets::TextureHandle requestTexture(std::string path);

    /**
     * @brief glTF 메시를 비동기로 요청한다. 첫 프레임 전에 부른다.
     *
     * 파싱은 로딩 전용 worker가 한다. 완료 이벤트는 프레임 경계에서 소비되고,
     * CPU 준비 후 uploadBytesPerFrame·uploadsPerFrame 예산 안에서 GPU로 올린다.
     * GPU 게시가 끝난 SceneProxy만 World에 추가한다.
     *
     * @param[in] path      contentRoot 기준 상대 경로.
     * @param[in] placement 논리 물체의 transform·color·texture·space이다.
     *                      mesh·localBounds는 무시하고 로딩 결과로 채운다.
     *                      transform에는 로딩된 노드 변환이 앞에 곱해진다.
     * @return CPU 메시 요청 핸들. 거부되면 무효 핸들.
     *
     * @note 반환된 핸들은 GPU 게시 직후 stale이 된다. CPU 사본은 게시 후
     *       해제되고 GPU 자원은 Renderer가 소유한다.
     * @note 같은 텍스처를 붙이려면 requestTexture()를 먼저 호출해야 한다.
     * @note 메인 스레드에서만 부른다.
     */
    [[nodiscard]]
    assets::MeshHandle requestMesh(std::string path, SceneObject placement);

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
     * @brief SceneObject의 CPU 텍스처 핸들을 현재 GPU 핸들로 바꾼다.
     *
     * 아직 업로드 전이면 pendingTextures_를, 업로드가 끝났으면
     * textureBindings_를 본다. 없으면 무효 핸들(단색 fallback)이다.
     */
    [[nodiscard]]
    renderer::TextureHandle findGpuTexture(assets::TextureHandle handle) const noexcept;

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

    /// @brief 아직 GPU 업로드를 기다리는 메시 요청이다.
    struct PendingMesh {
        assets::MeshHandle handle{};
        SceneObject placement{};

        /// @brief requestMesh() 시점에 확정한 예약 GPU 텍스처 핸들이다.
        renderer::TextureHandle gpuTexture{};

        /// @brief requestMesh() 시점부터 GPU 게시까지의 지연을 잰다.
        core::time::Timer requestTimer;
    };

    /// @brief GPU 업로드와 예약 핸들 채우기를 기다리는 텍스처 요청이다.
    struct PendingTexture {
        assets::TextureHandle handle{};
        renderer::TextureHandle gpu{};

        /// @brief requestTexture() 시점으로 GPU 게시까지의 지연을 잰다.
        core::time::Timer requestTimer;
    };

    /// @brief 업로드가 끝난 CPU 텍스처 핸들과 GPU 핸들의 대응이다.
    struct TextureBinding {
        assets::TextureHandle cpu{};
        renderer::TextureHandle gpu{};
    };

    /// @brief 로딩·업로드 누적 통계이다. logFrameSummary()가 비운다.
    struct AssetTotals {
        std::uint64_t loadEvents{0};
        std::uint64_t loadCompleted{0};
        std::uint64_t loadFailed{0};
        std::uint64_t loadStale{0};

        std::uint64_t meshCompleted{0};
        std::uint64_t textureCompleted{0};
        std::uint64_t meshFailed{0};
        std::uint64_t textureFailed{0};
        std::uint64_t textureUnreferenced{0};

        std::uint64_t uploads{0};
        std::uint64_t meshUploads{0};
        std::uint64_t textureUploads{0};
        std::uint64_t uploadBytes{0};
        std::uint64_t uploadDeferred{0};
        std::uint64_t uploadDropped{0};
    };

    /**
     * @brief 프레임 하나를 실행한다.
     *
     * @return Presented면 프레임 하나를 제시했다. Skipped면 최소화 · out-of-date로
     *         건너뛰었고, WindowClosed면 창이 닫혔다.
     */
    [[nodiscard]]
    PumpResult pumpFrame();

    /// @brief 완료 이벤트를 소비하고 예산 안에서 GPU 업로드·World 게시를 한다.
    void pumpAssets();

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

    /// @brief CPU 메시 요청과 CpuReady 결과를 소유한다.
    assets::AssetManager assetManager_;

    /// @brief 로딩 전용 Scheduler를 소유하는 비동기 로더이다.
    std::unique_ptr<assets::AsyncAssetLoader> assetLoader_;

    /// @brief CPU 준비 후 업로드 예산을 기다리는 요청들이다.
    std::vector<PendingMesh> pendingMeshes_;

    /// @brief CPU 준비 후 업로드 예산을 기다리는 텍스처 요청들이다.
    std::vector<PendingTexture> pendingTextures_;

    /// @brief 업로드가 끝난 CPU→GPU 텍스처 대응이다.
    /// @note 2-C2의 씬별 소유권이 들어오면 수명 정책을 함께 정리한다.
    std::vector<TextureBinding> textureBindings_;

    /// @brief 로딩·업로드 누적 통계이다.
    AssetTotals assetTotals_{};

    /// @brief renderer와 무관한 논리 씬이다. GPU 핸들을 보관하지 않는다.
    Scene scene_;

    /// @brief 씬을 기록하는 렌더러를 소유한다.
    std::unique_ptr<renderer::Renderer> renderer_;

    /// @brief 지속 상태인 렌더 월드이다. 앱이 run() 전에 채운다.
    renderer::World world_;

    /// @brief 이번 프레임에 그릴 visible 목록이다. 프레임 루프가 참조한다.
    renderer::DrawList drawList_;

    /// @brief 2-A5의 고정 카메라이다. 프레임 루프가 참조하므로 먼저 파괴하지 않는다.
    renderer::Camera camera_;

    /// @brief 프레임 루프를 소유한다. 렌더러 · 월드 · 카메라를 참조로 잡으므로
    ///        그보다 먼저 파괴한다 (멤버 선언 순서).
    std::unique_ptr<FrameLoop> frameLoop_;
};

} // namespace nxt::engine
