#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <nxt/assets/dataset/dataset_parser.hpp>
#include <nxt/assets/gltf/gltf_loader.hpp>
#include <nxt/assets/gltf/gltf_texture.hpp>
#include <nxt/assets/loading/asset_manager.hpp>
#include <nxt/assets/loading/events.hpp>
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
 * eventCapacity는 메시·텍스처·데이터셋 in-flight 한도 합보다 커야 한다. 그래야
 * 미소비 완료 이벤트가 최대 (3 * inFlightLimit)개인 동안 publish가 절대 실패하지
 * 않는다(무손실 게시).
 */
struct AsyncLoadConfig {
    /// @brief glTF 경로의 기준 디렉터리이다.
    std::filesystem::path contentRoot{};

    /// @brief 로딩 전용 worker 수이다. 0이면 1로 본다.
    std::size_t workerCount{1};

    /// @brief 로딩 잡 큐 용량이다. 3 * inFlightLimit 이상이어야 한다.
    std::size_t jobQueueCapacity{3 * gltf::kGltfBudgets.inFlightRequests};

    /// @brief 메시·텍스처·데이터셋 각각의 Queued + Loading 상태 동시 요청 수이다.
    std::size_t inFlightLimit{gltf::kGltfBudgets.inFlightRequests};

    /// @brief 완료 이벤트 큐 용량이다. 2의 거듭제곱, 3 * inFlightLimit보다 커야 한다.
    std::size_t eventCapacity{32};
};

/// @brief 한 번의 pump()가 처리한 완료 수이다.
struct AsyncLoadFrameStats {
    /// @brief 꺼낸 완료 이벤트 수이다.
    std::uint64_t events{0};

    /// @brief CpuReady로 반영한 전체 수이다.
    std::uint64_t completed{0};

    /// @brief Failed로 반영한 전체 수이다.
    std::uint64_t failed{0};

    /// @brief unload·세대 불일치로 폐기한 수이다.
    std::uint64_t stale{0};

    /// @brief CpuReady로 반영한 메시 수이다,
    std::uint64_t meshCompleted{0};

    /// @brief CpuReady로 반영한 텍스처 수이다.
    std::uint64_t textureCompleted{0};

    /// @brief CpuReady로 반영한 데이터셋 수이다.
    std::uint64_t datasetCompleted{0};

    /// @brief Failed로 반영한 메시 수이다.
    std::uint64_t meshFailed{0};

    /// @brief Failed로 반영한 텍스처 수이다.
    std::uint64_t textureFailed{0};

    /// @brief Failed로 반영한 데이터셋 수이다.
    std::uint64_t datasetFailed{0};

    /// @brief baseColorTexture 참조가 없어 단색으로 대체한 수이다. 실패가 아니다.
    std::uint64_t textureUnreferenced{0};
};

/**
 * @brief 메시·텍스처·데이터셋 파싱 잡을 제출하고 완료 핸들을 MPSC 이벤트로 받는 로더이다.
 *
 * 프레임용 Scheduler와 분리된 전용 Scheduler를 소유한다. 그래야 긴 파싱이
 * Renderer::cull()의 waitIdle()을 막지 않는다. 메인 스레드는 이 객체의
 * Scheduler에 waitIdle()을 부르지 않고, pump()로 완료만 소비한다.
 *
 * 결과 전달:
 * - worker는 요청 전용 Pending*Load에 CPU 결과를 완성한다.
 * - worker는 완료 핸들과 오류만 이벤트 큐에 게시한다.
 * - 메인 스레드의 pump()가 이벤트를 소비하고 AssetManager::complete()/fail()을
 *   호출한다.
 *
 * 계약:
 * - requestMesh()/requestTexture()/requestDataset()/pump()는 소유 스레드(메인) 하나만 부른다.
 * - worker는 AssetManager를 직접 만지지 않는다.
 * - start() → request*()/pump() → stop() → join() 순서로 쓴다.
 * - 종료 시 pump되지 않은 결과는 폐기된다. AssetManager보다 먼저 파괴하지 않는다.
 *
 * @note MeshParseFunction/TextureParseFunction/DatasetParseFunction은 테스트에서
 *       느린 I/O·파싱을 주입하는 seam이다. 비어 있으면 기본 파일 로더를 쓴다.
 */
class AsyncAssetLoader final {
public:
    /// @brief 메시 한 요청의 파싱 함수이다.
    using MeshParseFunction = std::function<gltf::GltfLoadResult(std::string_view path)>;

    /// @brief 텍스처 한 요청의 디코딩 함수이다.
    using TextureParseFunction = std::function<gltf::TextureLoadResult(std::string_view path)>;

    /// @brief 데이터셋 한 요청의 파싱 함수이다.
    using DatasetParseFunction = std::function<dataset::DatasetParseResult(std::string_view path)>;

    /**
     * @param[in] manager       완료를 반영할 AssetManager. 이 객체보다 오래 산다.
     * @param[in] config        로딩 설정.
     * @param[in] meshParse     메시 파싱 함수. 비어 있으면 기본 파일 로더를 쓴다.
     * @param[in] textureParse  텍스처 디코딩 함수. 비어 있으면 기본 파일 로더를 쓴다.
     * @param[in] datasetParse  데이터셋 파싱 함수. 비어 있으면 기본 파일 로더를 쓴다.
     */
    AsyncAssetLoader(AssetManager& manager, AsyncLoadConfig config, MeshParseFunction meshParse = {},
                     TextureParseFunction textureParse = {}, DatasetParseFunction datasetParse = {});

    ~AsyncAssetLoader();

    AsyncAssetLoader(const AsyncAssetLoader&) = delete;
    AsyncAssetLoader& operator=(const AsyncAssetLoader&) = delete;
    AsyncAssetLoader(AsyncAssetLoader&&) = delete;
    AsyncAssetLoader& operator=(AsyncAssetLoader&&) = delete;

    /// @brief 로딩 worker를 만든다.
    void start();

    /// @brief 새 요청을 막고 worker에 종료를 요청한다. 남은 잡은 실행된다.
    void stop() noexcept;

    /// @brief 로딩 worker가 끝날 때까지 기다린다. stop() 뒤에 부른다.
    void join();

    /**
     * @brief 메시 요청을 등록하고 파싱 잡을 제출한다.
     *
     * @return 등록된 CPU 메시 핸들. 정지 상태·in-flight 한도 초과·슬롯 고갈이면
     *         무효 핸들.
     */
    [[nodiscard]]
    MeshHandle requestMesh(std::string path, uint32_t sceneGeneration = 0);

    /**
     * @brief 텍스처 요청을 등록하고 디코딩 잡을 제출한다.
     *
     * @return 등록된 CPU 이미지 핸들. 정지 상태·in-flight 한도 초과·슬롯 고갈이면
     *         무효 핸들.
     */
    [[nodiscard]]
    TextureHandle requestTexture(std::string path, uint32_t sceneGeneration = 0);

    /**
     * @brief 데이터셋 요청을 등록하고 파싱 잡을 제출한다.
     *
     * 경로는 contentRoot 기준이 아니라 호출자가 준 파일시스템 경로를 그대로 쓴다.
     * 씬 세대 0(공유 자산)으로 요청해 씬 전환과 무관하게 완료를 반영한다.
     *
     * @return 등록된 CPU 데이터셋 핸들. 정지 상태·in-flight 한도 초과·슬롯 고갈이면
     *         무효 핸들.
     */
    [[nodiscard]]
    DatasetHandle requestDataset(std::string path, uint32_t sceneGeneration = 0);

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

    /// @brief 아직 pump되지 않은 전체 요청 수를 반환한다.
    [[nodiscard]]
    std::size_t inFlight() const noexcept {
        return meshInFlight_ + textureInFlight_ + datasetInFlight_;
    }

    /// @brief 아직 pump되지 않은 메시 요청 수를 반환한다.
    [[nodiscard]]
    std::size_t meshInFlight() const noexcept {
        return meshInFlight_;
    }

    /// @brief 아직 pump되지 않은 텍스처 요청 수를 반환한다.
    [[nodiscard]]
    std::size_t textureInFlight() const noexcept {
        return textureInFlight_;
    }

    /// @brief 아직 pump되지 않은 데이터셋 요청 수를 반환한다.
    [[nodiscard]]
    std::size_t datasetInFlight() const noexcept {
        return datasetInFlight_;
    }

    /// @brief 현재 씬 세대를 설정한다. pump()에서 늦은 완료 필터링에 쓰인다.
    void setCurrentSceneGeneration(uint32_t gen) noexcept {
        currentSceneGeneration_ = gen;
    }

private:
    /// @brief 메시 요청 전용 결과 저장소이다,
    struct PendingMeshLoad {
        MeshHandle handle{};
        CpuMesh mesh;
        gltf::GltfError error{gltf::GltfError::None};
        std::string detail;
        std::uint64_t readNs{0};
        std::uint64_t parseNs{0};
        std::optional<core::time::Timestamp> requestedAt;
        std::optional<core::time::Timestamp> parseStartedAt;
        std::optional<core::time::Timestamp> parseFinishedAt;
        uint32_t sceneGeneration{0};
    };

    /// @brief 텍스처 요청 전용 결과 저장소이다.
    struct PendingTextureLoad {
        TextureHandle handle{};
        CpuImage image;
        texture::TextureError error{texture::TextureError::None};
        std::string detail;
        std::uint32_t samplerIndex{texture::kNoSamplerIndex};
        std::uint64_t readNs{0};
        std::uint64_t decodeNs{0};
        std::optional<core::time::Timestamp> requestedAt;
        std::optional<core::time::Timestamp> parseStartedAt;
        std::optional<core::time::Timestamp> parseFinishedAt;
        uint32_t sceneGeneration{0};
    };

    /// @brief 데이터셋 요청 전용 결과 저장소이다.
    struct PendingDatasetLoad {
        DatasetHandle handle{};
        CpuDataset dataset;
        dataset::DatasetError error{};
        std::string detail;
        std::uint64_t readNs{0};
        std::uint64_t parseNs{0};
        std::optional<core::time::Timestamp> requestedAt;
        std::optional<core::time::Timestamp> parseStartedAt;
        std::optional<core::time::Timestamp> parseFinishedAt;
        uint32_t sceneGeneration{0};
    };

    void submitMesh(MeshHandle handle, std::string path, uint32_t sceneGeneration);
    void submitTexture(TextureHandle handle, std::string path, uint32_t sceneGeneration);
    void submitDataset(DatasetHandle handle, std::string path, uint32_t sceneGeneration);
    void onMeshCompleted(const MeshLoadCompleted& completed) noexcept;
    void onTextureCompleted(const TextureLoadCompleted& completed) noexcept;
    void onDatasetCompleted(const DatasetLoadCompleted& completed) noexcept;

    AssetManager& manager_;
    AsyncLoadConfig config_;
    MeshParseFunction meshParse_;
    TextureParseFunction textureParse_;
    DatasetParseFunction datasetParse_;
    jobs::StdThreadSource threadSource_;
    jobs::Scheduler scheduler_;
    event::EventQueue events_;
    event::Dispatcher dispatcher_;
    std::vector<std::shared_ptr<PendingMeshLoad>> pendingMeshes_;
    std::vector<std::shared_ptr<PendingTextureLoad>> pendingTextures_;
    std::vector<std::shared_ptr<PendingDatasetLoad>> pendingDatasets_;
    AsyncLoadFrameStats frameStats_{};
    std::size_t meshInFlight_{0};
    std::size_t textureInFlight_{0};
    std::size_t datasetInFlight_{0};
    bool started_{false};
    bool accepting_{false};
    uint32_t currentSceneGeneration_{0};
};

} // namespace nxt::assets
