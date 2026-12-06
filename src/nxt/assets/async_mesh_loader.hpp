#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <nxt/assets/asset_manager.hpp>
#include <nxt/assets/events.hpp>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event_queue.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <nxt/core/time/time.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace nxt::assets {

namespace event = ::nxt::core::event;
namespace jobs = ::nxt::core::jobs;

/**
 * @brief 비동기 로딩 설정이다.
 *
 * eventCapacity는 inFlightLimit보다 커야 한다. 그래야 미소비 완료 이벤트가
 * 최대 inFlightLimit개인 동안 publish가 절대 실패하지 않는다(무손실 게시).
 */
struct AsyncLoadConfig {
    /// @brief glTF 경로의 기준 디렉터리이다.
    std::filesystem::path contentRoot{};

    /// @brief 로딩 전용 worker 수이다. 0이면 1로 본다.
    std::size_t workerCount{1};

    /// @brief 로딩 잡 큐 용량이다. inFlightLimit 이상이어야 한다.
    std::size_t jobQueueCapacity{8};

    /// @brief Queued + Loading 상태로 동시에 둘 요청 수이다.
    std::size_t inFlightLimit{gltf::kGltfBudgets.inFlightRequests};

    /// @brief 완료 이벤트 큐 용량이다. 2의 거듭제곱, inFlightLimit보다 커야 한다.
    std::size_t eventCapacity{16};
};

/// @brief 한 번의 pump()가 처리한 완료 수이다.
struct AsyncLoadFrameStats {
    /// @brief 꺼낸 완료 이벤트 수이다.
    std::uint64_t events{0};

    /// @brief CpuReady로 반영한 수이다.
    std::uint64_t completed{0};

    /// @brief Failed로 반영한 수이다.
    std::uint64_t failed{0};

    /// @brief unload·세대 불일치로 폐기한 수이다.
    std::uint64_t stale{0};
};

/**
 * @brief 파싱 잡을 제출하고 완료 핸들을 MPSC 이벤트로 받는 로더이다.
 *
 * 프레임용 Scheduler와 분리된 전용 Scheduler를 소유한다. 그래야 긴 파싱이
 * Renderer::cull()의 waitIdle()을 막지 않는다. 메인 스레드는 이 객체의
 * Scheduler에 waitIdle()을 부르지 않고, pump()로 완료만 소비한다.
 *
 * 결과 전달:
 * - worker는 요청 전용 PendingLoad에 CpuMesh를 완성한다.
 * - worker는 MeshLoadCompleted{handle,error}만 이벤트 큐에 게시한다.
 * - 메인 스레드의 pump()가 이벤트를 소비하고 AssetManager::complete()/fail()을
 *   호출한다. CpuMesh는 PendingLoad가 소유하므로 이벤트 payload에 들어가지 않는다.
 *
 * 계약:
 * - request()/pump()는 소유 스레드(메인) 하나만 부른다.
 * - worker는 AssetManager를 직접 만지지 않는다.
 * - start() → request()/pump() → stop() → join() 순서로 쓴다.
 * - 종료 시 pump되지 않은 결과는 폐기된다. AssetManager보다 먼저 파괴하지 않는다.
 *
 * @note ParseFunction은 테스트에서 느린 I/O·파싱을 주입하는 seam이다.
 *       비어 있으면 gltf::loadGltfFile(contentRoot, path)을 쓴다.
 */
class AsyncMeshLoader final {
public:
    /// @brief 한 요청의 파싱 함수이다.
    using ParseFunction = std::function<gltf::GltfLoadResult(std::string_view path)>;

    /**
     * @param[in] manager 완료를 반영할 AssetManager. 이 객체보다 오래 산다.
     * @param[in] config  로딩 설정.
     * @param[in] parse   파싱 함수. 비어 있으면 기본 파일 로더를 쓴다.
     */
    AsyncMeshLoader(AssetManager& manager, AsyncLoadConfig config, ParseFunction parse = {});

    ~AsyncMeshLoader();

    AsyncMeshLoader(const AsyncMeshLoader&) = delete;
    AsyncMeshLoader& operator=(const AsyncMeshLoader&) = delete;
    AsyncMeshLoader(AsyncMeshLoader&&) = delete;
    AsyncMeshLoader& operator=(AsyncMeshLoader&&) = delete;

    /// @brief 로딩 worker를 만든다.
    void start();

    /// @brief 새 요청을 막고 worker에 종료를 요청한다. 남은 잡은 실행된다.
    void stop() noexcept;

    /// @brief 로딩 worker가 끝날 때까지 기다린다. stop() 뒤에 부른다.
    void join();

    /**
     * @brief 요청을 등록하고 파싱 잡을 제출한다.
     *
     * @return 등록된 CPU 요청 핸들. 정지 상태·in-flight 한도 초과·슬롯 고갈이면
     *         무효 핸들.
     *
     * @note 파싱을 기다리지 않는다. 반환 즉시 다음 프레임을 기록할 수 있다.
     */
    [[nodiscard]]
    MeshHandle request(std::string path);

    /**
     * @brief 프레임 경계에서 완료 이벤트를 소비해 AssetManager에 반영한다.
     *
     * 이번 호출에서 꺼낸 완료만 센다. 완료가 없으면 0을 돌려준다.
     */
    [[nodiscard]]
    AsyncLoadFrameStats pump();

    /// @brief 새 요청을 받는지 반환한다.
    [[nodiscard]]
    bool accepting() const noexcept {
        return accepting_;
    }

    /// @brief start()와 join() 사이인지 반환한다.
    [[nodiscard]]
    bool running() const noexcept {
        return started_;
    }

    /// @brief 로딩 worker 수를 반환한다.
    [[nodiscard]]
    std::size_t workerCount() const noexcept {
        return scheduler_.workerCount();
    }

    /// @brief 아직 pump되지 않은 요청 수를 반환한다.
    [[nodiscard]]
    std::size_t inFlight() const noexcept {
        return inFlight_;
    }

private:
    /**
     * @brief 요청 전용 결과 저장소이다.
     *
     * worker가 채우고 메인 스레드가 소비한다. shared_ptr로 잡이 소유하므로
     * 요청이 unload돼도 worker가 안전하게 쓸 수 있고, 결과는 이벤트가
     * 도착할 때까지 유지된다.
     */
    struct PendingLoad {
        MeshHandle handle{};
        CpuMesh mesh;
        gltf::GltfError error{gltf::GltfError::None};
        std::string detail;
        std::uint64_t readNs{0};
        std::uint64_t parseNs{0};
        std::optional<core::time::Timestamp> requestedAt;
        std::optional<core::time::Timestamp> parseStartedAt;
        std::optional<core::time::Timestamp> parseFinishedAt;
    };

    void submit(MeshHandle handle, std::string path);
    void onCompleted(const MeshLoadCompleted& completed) noexcept;

    AssetManager& manager_;
    AsyncLoadConfig config_;
    ParseFunction parse_;
    jobs::StdThreadSource threadSource_;
    jobs::Scheduler scheduler_;
    event::EventQueue events_;
    event::Dispatcher dispatcher_;
    std::vector<std::shared_ptr<PendingLoad>> pending_;
    AsyncLoadFrameStats frameStats_{};
    std::size_t inFlight_{0};
    bool started_{false};
    bool accepting_{false};
};

} // namespace nxt::assets
