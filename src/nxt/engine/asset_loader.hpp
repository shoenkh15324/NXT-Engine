#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <nxt/assets/dataset/dataset_contract.hpp>
#include <nxt/assets/loading/asset_manager.hpp>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <nxt/assets/types/asset_type.hpp>
#include <nxt/assets/types/cpu_dataset.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/material_registry.hpp>
#include <nxt/engine/scene/material_snapshot.hpp>
#include <nxt/engine/scene/scene.hpp>
#include <nxt/renderer/mesh/mesh_handle.hpp>
#include <nxt/renderer/texture/texture_handle.hpp>
#include <span>
#include <string>
#include <vector>

namespace nxt::renderer {
class Renderer;
class World;
} // namespace nxt::renderer

namespace nxt::engine {

/**
 * @brief 애셋 로더 설정이다 (3-D0-1).
 */
struct AssetLoaderDesc {
    /// @brief glTF 경로의 기준 디렉토리이다.
    std::filesystem::path contentRoot{"content"};

    /// @brief 로딩 전용 worker 수이다. 0이면 1로 본다.
    std::size_t loadWorkerCount = 1;

    /// @brief 배치 변환 적용 여부이다 (3-C4).
    bool transformEnabled = true;

    /// @brief 프레임당 GPU 업로드 바이트 예산이다. 0이면 기본값(16MiB)을 쓴다.
    std::uint64_t uploadBytesPerFrame = 0;
};

/**
 * @brief 비동기 애셋 로딩과 예산 기반 GPU 업로드를 조율한다.
 *
 * Engine의 god class 방지를 위해 애셋 관련 책임을 이곳으로 옮긴다.
 * AssetManager(CPU 요청·결과)와 AsyncAssetLoader(비동기 파싱)를 소유하고,
 * 완료된 CPU 데이터를 renderer의 예산 안에서 GPU로 올리고 World에 SceneProxy를
 * 게시한다.
 *
 * @note renderer·world·scene 참조는 Engine이 소유하므로 이 객체보다 오래 살아야 한다.
 * @note Thread safety: thread-safe하지 않다. 메인 스레드 전용이다.
 */
class AssetLoader final {
public:
    /**
     * @brief 애셋 로더를 만든다.
     *
     * @param[in] renderer  GPU 업로드(mesh/texture)를 수행할 렌더러.
     * @param[in] world     업로드 완료 후 SceneProxy를 게시할 렌더 월드.
     * @param[in] scene     논리 씬. requestMesh로 추가된 물체를 기록한다.
     * @param[in] desc      설정 묶음.
     */
    AssetLoader(renderer::Renderer& renderer, renderer::World& world, Scene& scene, const AssetLoaderDesc& desc);

    ~AssetLoader();

    AssetLoader(const AssetLoader&) = delete;
    AssetLoader& operator=(const AssetLoader&) = delete;
    AssetLoader(AssetLoader&&) = delete;
    AssetLoader& operator=(AssetLoader&&) = delete;

    /// @brief 로딩 worker를 만든다.
    void start();

    /// @brief 새 요청을 막고 worker에 종료를 요청한다.
    void stop() noexcept;

    /// @brief 로딩 worker가 끝날 때까지 기다린다. stop() 뒤에 부른다.
    void join();

    /**
     * @brief glTF 메시를 비동기로 요청한다.
     *
     * @param[in] path      contentRoot 기준 상대 경로.
     * @param[in] placement 논리 물체의 transform·color·texture·space이다.
     * @param[in] ownership 자산 소유권. 기본값은 App(공유 자원)이다.
     * @return CPU 메시 요청 핸들. 거부되면 무효 핸들.
     */
    [[nodiscard]]
    assets::MeshHandle requestMesh(std::string path, SceneObject placement, assets::AssetOwnership ownership,
                                   uint32_t sceneGeneration);

    /**
     * @brief glTF의 base color 이미지를 비동기로 요청하고 CPU 핸들을 반환한다.
     *
     * @param[in] path      contentRoot 기준 glTF 경로.
     * @param[in] ownership 자산 소유권. 기본값은 App(공유 자원)이다.
     * @return CPU 이미지 요청 핸들. 요청이 거부되면 무효 핸들.
     */
    [[nodiscard]]
    assets::TextureHandle requestTexture(std::string path,
                                         assets::AssetOwnership ownership = assets::AssetOwnership::App,
                                         uint32_t sceneGeneration = 0);

    /**
     * @brief 데이터셋 파일을 비동기로 파싱 요청한다 (6-C1).
     *
     * 경로는 contentRoot 기준이 아니라 호출자가 준 파일시스템 경로를 그대로 쓴다.
     * 씬 세대에 묶지 않으므로 씬 전환과 무관하게 완료를 반영한다.
     *
     * @param[in] path 데이터셋 파일 경로(.raw 또는 .csv).
     * @return CPU 데이터셋 요청 핸들. 거부되면 무효 핸들.
     */
    [[nodiscard]]
    assets::DatasetHandle requestDataset(std::string path);

    /// @brief CpuReady인 데이터셋을 반환한다. 아니면 nullptr.
    [[nodiscard]]
    const assets::CpuDataset* resolveDataset(assets::DatasetHandle handle) const noexcept;

    /// @brief Failed 데이터셋의 오류를 반환한다. 아니면 nullopt.
    [[nodiscard]]
    std::optional<assets::dataset::DatasetError> datasetError(assets::DatasetHandle handle) const noexcept;

    /// @brief 지정한 데이터셋 핸들의 CPU 자산을 해제한다.
    void unloadDataset(assets::DatasetHandle handle) noexcept;

    /**
     * @brief CPU 재질 서술을 등록하고 핸들을 반환한다.
     * @return 등록된 핸들. 슬롯이 고갈되면 무효 핸들.
     */
    [[nodiscard]]
    assets::MaterialHandle createMaterial(assets::MaterialDesc desc);

    /**
     * @brief 재질 서술을 찾는다.
     * @return 유효한 핸들이면 서술, 아니면 nullptr.
     */
    [[nodiscard]]
    const assets::MaterialDesc* findMaterial(assets::MaterialHandle handle) const noexcept;

    /**
     * @brief 재질을 해제한다.
     * @return 해제했으면 true.
     */
    bool destroyMaterial(assets::MaterialHandle handle) noexcept;

    /**
     * @brief 물체의 재질을 게시용 스냅샷으로 해석한다.
     *
     * 재질 핸들이 유효하면 재질 서술을, 아니면 물체의 기존 color·texture를 쓴다.
     * 만료된 재질 핸들은 경고 로그를 남기고 기존 필드로 폴백한다.
     */
    [[nodiscard]]
    MaterialSnapshot resolveObjectMaterial(const SceneObject& object) const;

    /**
     * @brief 프레임 경계에서 완료 이벤트를 소비하고 예산 안에서 GPU 업로드·World 게시를 한다.
     */
    void pump();

    /**
     * @brief SceneObject의 CPU 텍스처 핸들을 현재 GPU 핸들로 바꾼다.
     *
     * 아직 업로드 전이면 pendingTextures_를, 업로드가 끝났으면 textureBindings_를 본다.
     */
    [[nodiscard]]
    renderer::TextureHandle findGpuTexture(assets::TextureHandle handle) const noexcept;

    /**
     * @brief 종료 시 예약된 GPU 슬롯과 CPU 요청을 정리한다.
     *
     * renderer_가 살아 있을 때 호출해야 한다. Engine 소멸자에서 renderer_ 파괴 전에 부른다.
     */
    void shutdown();

    /// @brief 지정한 메시 핸들의 CPU 자산을 해제한다.
    void unloadMesh(assets::MeshHandle handle) noexcept;

    /// @brief 지정한 텍스처 핸들의 CPU 자산을 해제한다.
    void unloadTexture(assets::TextureHandle handle) noexcept;

    /**
     * @brief 이전 씬이 남긴 미완료 로딩·업로드를 취소한다 (2-C5).
     *
     * 씬이 사라졌으므로 그 씬에 게시할 메시 요청은 모두 버린다. 텍스처는
     * Scene 소유만 버리고 App 소유는 공유 자산이므로 계속 로딩한다.
     * 예약한 GPU 슬롯과 CPU 요청도 함께 정리해 슬롯·바이트가 누적되지 않게 한다.
     *
     * @note 소유권을 읽으므로 씬 소유 핸들을 unload하기 전에 부른다.
     */
    void cancelPendingSceneWork() noexcept;

    /**
     * @brief 언로드한 씬이 쓰던 CPU→GPU 텍스처 바인딩을 제거한다 (2-C5).
     *
     * 바인딩은 CPU 핸들로 GPU 핸들을 찾는 표이다. 씬이 사라진 뒤에도 남기면
     * 전환마다 누적되므로, 그 씬이 소유했던 텍스처만 지운다.
     *
     * @param[in] sceneTextures 언로드한 씬의 소유 텍스처 핸들 목록.
     */
    void releaseSceneTextureBindings(std::span<const assets::TextureHandle> sceneTextures) noexcept;

    /**
     * @brief 씬 소유 GPU 자원을 마지막 사용 프레임 뒤로 미뤄 파괴한다.
     *
     * @param[in] frameIndex 마지막으로 이 자원들을 쓴 프레임 레인 인덱스.
     *                       nullopt이면 즉시 파괴한다.
     */
    void unloadSceneGpu(std::optional<std::uint32_t> frameIndex) noexcept;

    /// @brief 현재 씬 세대를 설정한다. pump()에서 늦은 완료 필터링에 쓰인다.
    void setSceneGeneration(uint32_t gen) noexcept;

    /**
     * @brief 로딩·업로드 누적 통계이다.
     */
    struct AssetTotals {
        std::uint64_t loadEvents{0};
        std::uint64_t loadCompleted{0};
        std::uint64_t loadFailed{0};
        std::uint64_t loadStale{0};

        std::uint64_t meshCompleted{0};
        std::uint64_t textureCompleted{0};
        std::uint64_t datasetCompleted{0};
        std::uint64_t meshFailed{0};
        std::uint64_t textureFailed{0};
        std::uint64_t datasetFailed{0};
        std::uint64_t textureUnreferenced{0};

        std::uint64_t uploads{0};
        std::uint64_t meshUploads{0};
        std::uint64_t textureUploads{0};
        std::uint64_t uploadBytes{0};
        std::uint64_t uploadDeferred{0};
        std::uint64_t uploadDropped{0};
    };

    /**
     * @brief 로딩·업로드 누적 통계를 반환한다. Engine::logFrameSummary가 소비한다.
     */
    [[nodiscard]]
    const AssetTotals& totals() const noexcept;

    /**
     * @brief CPU 요청·데이터의 생존 수와 바이트를 반환한다.
     *
     * 씬 전환·종료 뒤 기준선(0)으로 돌아왔는지 검증하는 데 쓴다 (2-C5).
     */
    [[nodiscard]]
    assets::AssetManagerStats assetStats() const noexcept {
        return assetManager_.stats();
    }

    /// @brief 누적 통계를 0으로 리셋한다. logFrameSummary 호출 후 부른다.
    void clearTotals() noexcept;

    /// @brief 실제로 만든 로딩 worker 수를 반환한다.
    [[nodiscard]]
    std::size_t workerCount() const noexcept;

private:
    /// @brief 아직 GPU 업로드를 기다리는 메시 요청이다.
    struct PendingMesh {
        assets::MeshHandle handle{};
        SceneObject placement{};

        /// @brief requestMesh() 시점에 확정한 재질 스냅샷이다.
        MaterialSnapshot materialSnapshot{};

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

    /// @brief 한 번의 pump()에서 쓸 수 있는 GPU 업로드 예산이다.
    struct UploadBudget {
        /// @brief 남은 스테이징 바이트 한도.
        std::uint64_t bytesLeft{0};

        /// @brief 남은 업로드 허용 횟수.
        std::uint32_t uploadsLeft{0};
    };

    /// @brief 준비된 텍스처를 예산 안에서 GPU에 올리고 CPU 사본을 정리한다.
    void pumpTextures(UploadBudget& budget);

    /// @brief 준비된 메시를 예산 안에서 GPU에 올리고 World에 게시한다.
    void pumpMeshes(UploadBudget& budget);

    renderer::Renderer& renderer_;
    renderer::World& world_;
    Scene& scene_;
    assets::AssetManager assetManager_;
    MaterialRegistry materials_;
    std::unique_ptr<assets::AsyncAssetLoader> assetLoader_;

    /// @brief 배치 변환 적용 여부이다 (3-C4). false면 노드 변환만 게시한다.
    bool transformEnabled_{true};

    /// @brief 프레임당 GPU 업로드 바이트 예산이다. 0이면 기본값으로 초기화한다.
    std::uint64_t uploadBytesPerFrame_{};

    std::vector<PendingMesh> pendingMeshes_;
    std::vector<PendingTexture> pendingTextures_;
    std::vector<TextureBinding> textureBindings_;

    /// @brief 요청한 데이터셋 핸들이다 (6-C1). 종료 시 남은 자산을 정리한다.
    std::vector<assets::DatasetHandle> datasetHandles_;

    AssetTotals assetTotals_{};

    /// @brief 씬이 소유한 GPU Mesh 핸들 목록이다. 씬 언로드 시 지연 파괴한다.
    std::vector<renderer::MeshHandle> sceneOwnedGpuMeshes_;

    /// @brief 씬이 소유한 GPU Texture 핸들 목록이다. 씬 언로드 시 지연 파괴한다.
    std::vector<renderer::TextureHandle> sceneOwnedGpuTextures_;
};

} // namespace nxt::engine
