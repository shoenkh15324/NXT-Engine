#include <algorithm>
#include <array>
#include <format>
#include <nxt/assets/dataset/dataset_volume_mapping.hpp>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <nxt/assets/texture/texture_contract.hpp>
#include <nxt/assets/types/cpu_image.hpp>
#include <nxt/assets/types/cpu_mesh.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/asset_loader.hpp>
#include <nxt/engine/scene/scene_proxy_bridge.hpp>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <nxt/renderer/renderer.hpp>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace nxt::engine {

namespace {

static_assert(sizeof(assets::CpuVertex) == renderer::kCpuVertexStride,
              "CPU 정점 크기와 GPU 정점 stride가 같아야 한다 (4-B1: position+texCoord+normal = 32)");

/// @brief GPU 업로드를 기다리는 메시 요청의 상한이다.
constexpr std::size_t kMaxPendingMeshes = 16;

/// @brief GPU 업로드를 기다리는 텍스처 요청의 상한이다.
constexpr std::size_t kMaxPendingTextures = 16;

/// @brief 데이터셋 볼륨 업로드 한 번에 변환·스테이징하는 최대 바이트이다.
///        프레임 예산을 넘지 않게 하면서 큰 scratch 할당을 제한한다 (6-C2).
constexpr std::uint64_t kDatasetUploadChunkBytes = 1024ull * 1024ull;

/// @brief RGBA32F 볼륨 텍셀 하나의 바이트 수이다.
constexpr std::uint64_t kDatasetVolumeTexelBytes =
    static_cast<std::uint64_t>(assets::dataset::kDatasetVolumeChannels) * sizeof(float);

/// @brief 나노초를 밀리초 실수로 바꾼다. 지연 로그에 쓴다.
constexpr double nsToMs(std::uint64_t ns) noexcept {
    return static_cast<double>(ns) / 1.0e6;
}

/**
 * @brief glTF의 column-major 16개 float를 Mat4로 옮긴다.
 */
[[nodiscard]]
math::Mat4 columnMajorMat4(const std::array<float, 16>& elements) noexcept {
    math::Mat4 matrix;
    for (std::uint32_t row = 0; row < 4; ++row) {
        for (std::uint32_t column = 0; column < 4; ++column) {
            matrix(row, column) = elements[(column * 4u) + row];
        }
    }
    return matrix;
}

/// @brief CpuBounds를 math::Aabb로 옮긴다.
[[nodiscard]]
math::Aabb cpuBoundsToAabb(const assets::CpuBounds& bounds) noexcept {
    return {
        .min = {bounds.min[0], bounds.min[1], bounds.min[2]},
        .max = {bounds.max[0], bounds.max[1], bounds.max[2]},
    };
}

} // namespace

AssetLoader::AssetLoader(renderer::Renderer& renderer, renderer::World& world, Scene& scene,
                         const AssetLoaderDesc& desc)
    : renderer_(renderer),
      world_(world),
      scene_(scene),
      assetLoader_(std::make_unique<assets::AsyncAssetLoader>(
          assetManager_,
          assets::AsyncLoadConfig{
              .contentRoot = desc.contentRoot,
              .workerCount = (desc.loadWorkerCount == 0) ? 1 : desc.loadWorkerCount,
          })),
      transformEnabled_(desc.transformEnabled),
      uploadBytesPerFrame_((desc.uploadBytesPerFrame == 0) ? assets::gltf::kGltfBudgets.uploadBytesPerFrame
                                                           : desc.uploadBytesPerFrame) {}

AssetLoader::~AssetLoader() {
    // AssetManager보다 먼저 파괴되지 않아야 한다. 생성 순서는 멤버 선언 순서를 따른다.
    if (assetLoader_) {
        assetLoader_->stop();
        assetLoader_->join();
    }
}

void AssetLoader::start() {
    assetLoader_->start();
    NXT_LOG_INFO(Assets, Loaders, "load worker pool ready: workers={}", assetLoader_->workerCount());
}

void AssetLoader::stop() noexcept {
    if (assetLoader_) {
        assetLoader_->stop();
    }
}

void AssetLoader::join() {
    if (assetLoader_) {
        assetLoader_->join();
    }
}

assets::MeshHandle AssetLoader::requestMesh(std::string path, SceneObject placement, assets::AssetOwnership ownership,
                                            uint32_t sceneGeneration) {
    placement.mesh = {};

    if (pendingMeshes_.size() >= kMaxPendingMeshes) {
        NXT_LOG_ERROR(Assets, Loaders, "mesh request rejected: pending={} path={}", pendingMeshes_.size(), path);
        return {};
    }

    const MaterialSnapshot materialSnapshot = resolveObjectMaterial(placement);

    core::time::Timer requestTimer;
    const assets::MeshHandle handle = assetLoader_->requestMesh(std::move(path), sceneGeneration);
    if (!handle.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "mesh request rejected: loader busy");
        return handle;
    }

    // AssetManager에 소유권을 기록한다.
    (void)assetManager_.setOwnership<assets::CpuMesh>(handle, ownership);

    // 씬 전용 자원이면 Scene이 소유 핸들을 추적하게 한다.
    if (ownership == assets::AssetOwnership::Scene) {
        scene_.registerOwnedMesh(handle);
    }

    placement.mesh = handle;
    pendingMeshes_.push_back(PendingMesh{
        .handle = handle,
        .placement = placement,
        .materialSnapshot = materialSnapshot,
        .requestTimer = requestTimer,
    });
    scene_.add(std::move(placement));
    return handle;
}

assets::TextureHandle AssetLoader::requestTexture(std::string path, assets::AssetOwnership ownership,
                                                  uint32_t sceneGeneration) {
    if (pendingTextures_.size() >= kMaxPendingTextures) {
        NXT_LOG_ERROR(Assets, Loaders, "texture request rejected: pending={} path={}", pendingTextures_.size(), path);
        return {};
    }

    const renderer::TextureHandle gpu = renderer_.reserveTexture();
    if (!gpu.valid()) {
        NXT_LOG_ERROR(Assets, Loaders, "texture request rejected: registry full path={}", path);
        return {};
    }

    // App 소유 텍스처는 씬 세대에 묶지 않는다 (0). 씬이 바뀌어도 공유 자산으로
    // 계속 로딩돼야 하므로 완료가 stale로 폐기되면 안 된다 (2-C5).
    const uint32_t loadGeneration = (ownership == assets::AssetOwnership::Scene) ? sceneGeneration : 0;

    core::time::Timer requestTimer;
    const assets::TextureHandle handle = assetLoader_->requestTexture(std::move(path), loadGeneration);
    if (!handle.valid()) {
        renderer_.destroyTexture(gpu);
        NXT_LOG_ERROR(Assets, Loaders, "texture request rejected: loader busy");
        return {};
    }

    // AssetManager에 소유권을 기록한다.
    (void)assetManager_.setOwnership<assets::CpuImage>(handle, ownership);

    // 씬 전용 자원이면 Scene이 소유 핸들을 추적하게 한다.
    if (ownership == assets::AssetOwnership::Scene) {
        scene_.registerOwnedTexture(handle);
    }

    pendingTextures_.push_back(PendingTexture{.handle = handle, .gpu = gpu, .requestTimer = requestTimer});
    return handle;
}

assets::dataset::DatasetId AssetLoader::requestDataset(std::string path) {
    core::time::Timer requestTimer;
    datasetTiming_ = DatasetTiming{};

    // 교체: 진행 중인 이전 요청만 취소한다. 활성 볼륨은 새 요청이 Ready가 될 때까지 유지된다.
    if (pendingDataset_.has_value()) {
        cancelPendingDataset();
    }

    const assets::dataset::DatasetId id = datasetService_.beginRequest(path);

    // 데이터셋은 씬에 묶지 않는다(세대 0). 씬 전환과 무관하게 완료를 반영한다.
    const assets::DatasetHandle handle = assetLoader_->requestDataset(path, 0);
    if (!handle.valid()) {
        datasetTiming_.requestLatencyNs = requestTimer.elapsedNs();
        NXT_LOG_ERROR(Assets, Loaders, "dataset request rejected: id={} loader busy path={} requestLatency={:.3f}ms",
                      id.value, path, nsToMs(datasetTiming_.requestLatencyNs));
        (void)datasetService_.markFailed(id, assets::dataset::DatasetError{
                                                   .code = assets::dataset::DatasetErrorCode::MemoryLimitExceeded,
                                                   .stage = assets::dataset::DatasetStage::Parse,
                                               });
        return id;
    }

    (void)assetManager_.setOwnership<assets::CpuDataset>(handle, assets::AssetOwnership::App);
    (void)datasetService_.markLoading(id);
    datasetTiming_.requestLatencyNs = requestTimer.elapsedNs();
    pendingDataset_ = PendingDataset{
        .id = id,
        .handle = handle,
        .uploadCpuNs = 0,
        .uploadGpuNs = 0,
        .requestTimer = requestTimer,
        .uploadTimer = core::time::Timer{},
    };

    NXT_LOG_INFO(Assets, Loaders,
                 "dataset request: id={} generation={} path={} state=loading stage=parse requestLatency={:.3f}ms",
                 id.value, datasetService_.generation(), path, nsToMs(datasetTiming_.requestLatencyNs));
    return id;
}

assets::dataset::DatasetStatus AssetLoader::datasetStatus(assets::dataset::DatasetId id) const noexcept {
    return datasetService_.status(id);
}

assets::dataset::DatasetStatus AssetLoader::latestDatasetStatus() const noexcept {
    return datasetService_.latestStatus();
}

assets::dataset::DatasetStatus AssetLoader::activeDatasetStatus() const noexcept {
    return datasetService_.activeStatus();
}

bool AssetLoader::cancelDataset(assets::dataset::DatasetId id) noexcept {
    if (pendingDataset_.has_value() && (pendingDataset_->id == id)) {
        cancelPendingDataset();
        return true;
    }
    return datasetService_.markCancelled(id);
}

void AssetLoader::cancelPendingDataset() noexcept {
    if (!pendingDataset_.has_value()) {
        return;
    }
    const assets::dataset::DatasetId id = pendingDataset_->id;
    if (pendingDataset_->uploadStarted) {
        renderer_.cancelVolumeUpload();
    }
    if (pendingDataset_->handle.valid()) {
        (void)assetManager_.unload<assets::CpuDataset>(pendingDataset_->handle);
    }
    (void)datasetService_.markCancelled(id);
    pendingDataset_.reset();
    NXT_LOG_INFO(Assets, Loaders, "dataset cancelled: id={} path={} state=cancelled",
                 id.value, datasetService_.status(id).sourcePath);
}

void AssetLoader::failPendingDataset(assets::dataset::DatasetError error, const char* detail) {
    if (!pendingDataset_.has_value()) {
        return;
    }
    const assets::dataset::DatasetId id = pendingDataset_->id;
    const std::string path = datasetService_.status(id).sourcePath;
    (void)datasetService_.markFailed(id, error);
    if (pendingDataset_->uploadStarted) {
        renderer_.cancelVolumeUpload();
    }
    if (pendingDataset_->handle.valid()) {
        (void)assetManager_.unload<assets::CpuDataset>(pendingDataset_->handle);
    }
    pendingDataset_.reset();

    NXT_LOG_ERROR(Assets, Loaders,
                  "dataset upload failed: id={} path={} state=failed error={} category={} stage={} messageKey={} "
                  "detail={}",
                  id.value, path, assets::dataset::toString(error.code),
                  assets::dataset::toString(assets::dataset::categoryOf(error.code)),
                  assets::dataset::toString(error.stage), error.messageKey(), detail);
}

renderer::TextureHandle AssetLoader::findGpuTexture(assets::TextureHandle handle) const noexcept {
    if (!handle.valid()) {
        return {};
    }

    for (const PendingTexture& pending : pendingTextures_) {
        if (pending.handle == handle) {
            return pending.gpu;
        }
    }

    for (const TextureBinding& binding : textureBindings_) {
        if (binding.cpu == handle) {
            return binding.gpu;
        }
    }

    return {};
}

assets::MaterialHandle AssetLoader::createMaterial(assets::MaterialDesc desc) {
    return materials_.add(std::move(desc));
}

const assets::MaterialDesc* AssetLoader::findMaterial(assets::MaterialHandle handle) const noexcept {
    return materials_.find(handle);
}

bool AssetLoader::destroyMaterial(assets::MaterialHandle handle) noexcept {
    return materials_.destroy(handle);
}

MaterialSnapshot AssetLoader::resolveObjectMaterial(const SceneObject& object) const {
    if (object.material.valid()) {
        if (const assets::MaterialDesc* material = materials_.find(object.material)) {
            return MaterialSnapshot{
                .baseColor = {material->baseColorFactor[0], material->baseColorFactor[1], material->baseColorFactor[2]},
                .texture = findGpuTexture(material->baseColorTexture),
                .metallic = material->metallic,
                .roughness = material->roughness};
        }
        NXT_LOG_WARN(Assets, Loaders, "material handle rejected: index={} generation={}", object.material.index(),
                     object.material.generation());
    }
    return MaterialSnapshot{
        .baseColor = object.color, .texture = findGpuTexture(object.texture), .metallic = 0.0f, .roughness = 1.0f};
}

void AssetLoader::shutdown() {
    // 로딩 worker를 먼저 멈춘다.
    if (assetLoader_) {
        assetLoader_->stop();
        assetLoader_->join();
    }

    // GPU 예약만 잡힌 텍스처를 먼저 정리한다. renderer_가 살아 있을 때 파괴해야 한다.
    if (!pendingTextures_.empty()) {
        NXT_LOG_INFO(Assets, Loaders, "shutdown: unloading pending textures={}", pendingTextures_.size());
        for (const PendingTexture& pending : pendingTextures_) {
            renderer_.destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
        }
        pendingTextures_.clear();
    }

    // 아직 GPU 게시 전인 메시 요청을 해제한다.
    if (!pendingMeshes_.empty()) {
        NXT_LOG_INFO(Assets, Loaders, "shutdown: unloading pending meshes={}", pendingMeshes_.size());
        for (const PendingMesh& pending : pendingMeshes_) {
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
        }
        pendingMeshes_.clear();
    }

    // 데이터셋: 진행 중인 업로드와 CPU 요청을 취소한다. 활성 GPU 볼륨은 renderer가 정리한다.
    if (pendingDataset_.has_value()) {
        NXT_LOG_INFO(Assets, Loaders, "shutdown: cancelling pending dataset id={}", pendingDataset_->id.value);
        cancelPendingDataset();
    }
    datasetService_.clear();

    const assets::AssetManagerStats assetStats = assetManager_.stats();
    NXT_ASSERT(assetStats.liveRequests == 0);
    NXT_ASSERT(assetStats.cpuReady == 0);
    NXT_ASSERT(assetStats.cpuBytes == 0);
    NXT_ASSERT(assetStats.liveTextureRequests == 0);
    NXT_ASSERT(assetStats.cpuImages == 0);
    NXT_ASSERT(assetStats.cpuImageBytes == 0);
    NXT_ASSERT(assetStats.liveDatasetRequests == 0);
    NXT_ASSERT(assetStats.cpuDatasets == 0);
    NXT_ASSERT(assetStats.cpuDatasetBytes == 0);
    NXT_LOG_INFO(Assets, Loaders,
                 "assets shutdown: meshLive={} meshCpuReady={} meshBytes={} textureLive={} textureCpuReady={} "
                 "textureBytes={} datasetLive={} datasetCpuReady={} datasetBytes={}",
                 assetStats.liveRequests, assetStats.cpuReady, assetStats.cpuBytes, assetStats.liveTextureRequests,
                 assetStats.cpuImages, assetStats.cpuImageBytes, assetStats.liveDatasetRequests,
                 assetStats.cpuDatasets, assetStats.cpuDatasetBytes);
}

void AssetLoader::pump() {
    if (!assetLoader_) {
        return;
    }

    const assets::AsyncLoadFrameStats loaded = assetLoader_->pump();
    assetTotals_.loadEvents += loaded.events;
    assetTotals_.loadCompleted += loaded.completed;
    assetTotals_.loadFailed += loaded.failed;
    assetTotals_.loadStale += loaded.stale;
    assetTotals_.meshCompleted += loaded.meshCompleted;
    assetTotals_.textureCompleted += loaded.textureCompleted;
    assetTotals_.datasetCompleted += loaded.datasetCompleted;
    assetTotals_.meshFailed += loaded.meshFailed;
    assetTotals_.textureFailed += loaded.textureFailed;
    assetTotals_.datasetFailed += loaded.datasetFailed;
    assetTotals_.textureUnreferenced += loaded.textureUnreferenced;

    UploadBudget budget{.bytesLeft = uploadBytesPerFrame_,
                        .uploadsLeft = assets::gltf::kGltfBudgets.uploadsPerFrame};
    pumpTextures(budget);
    pumpMeshes(budget);
    pumpDatasets(budget);
}

void AssetLoader::pumpDatasets(UploadBudget& budget) {
    if (!pendingDataset_.has_value()) {
        return;
    }
    PendingDataset& pending = *pendingDataset_;
    const std::optional<assets::AssetState> state = assetManager_.state<assets::CpuDataset>(pending.handle);

    if (!state) {
        // 요청이 외부에서 unload됐다. 스테이징만 정리하고 활성 볼륨은 유지한다.
        if (pending.uploadStarted) {
            renderer_.cancelVolumeUpload();
        }
        (void)datasetService_.markCancelled(pending.id);
        pendingDataset_.reset();
        return;
    }

    if (*state == assets::AssetState::Failed) {
        const std::optional<assets::dataset::DatasetError> error =
            assetManager_.error<assets::CpuDataset>(pending.handle);
        const assets::dataset::DatasetError failure =
            error.value_or(assets::dataset::DatasetError{
                .code = assets::dataset::DatasetErrorCode::MalformedValue,
                .stage = assets::dataset::DatasetStage::Parse,
            });
        (void)datasetService_.markFailed(pending.id, failure);
        if (pending.uploadStarted) {
            renderer_.cancelVolumeUpload();
        }
        (void)assetManager_.unload<assets::CpuDataset>(pending.handle);
        pendingDataset_.reset();
        return;
    }

    if (*state != assets::AssetState::CpuReady) {
        return;
    }

    const assets::CpuDataset* dataset = assetManager_.resolve<assets::CpuDataset>(pending.handle);
    if (dataset == nullptr) {
        return;
    }
    peakDatasetCpuBytes_ = std::max(peakDatasetCpuBytes_, dataset->byteSize());

    if (!pending.uploadStarted) {
        if (budget.bytesLeft < kDatasetVolumeTexelBytes) {
            ++assetTotals_.uploadDeferred;
            ++assetTotals_.datasetUploadDeferred;
            return;
        }
        const std::uint64_t totalUploadBytes = renderer_.volumeUploadBytes();
        if ((totalUploadBytes == 0) || !renderer_.beginVolumeUpload(totalUploadBytes)) {
            ++assetTotals_.datasetFailed;
            ++assetTotals_.uploadDropped;
            failPendingDataset(assets::dataset::DatasetError{
                                   .code = assets::dataset::DatasetErrorCode::UploadFailed,
                                   .stage = assets::dataset::DatasetStage::Upload,
                               },
                               "volume upload could not start");
            return;
        }

        const assets::dataset::DatasetMetadata& metadata = dataset->metadata;
        (void)datasetService_.markUploading(pending.id, metadata, metadata.fileBytes, metadata.fileBytes,
                                            totalUploadBytes);
        pending.uploadStarted = true;
        pending.totalUploadBytes = totalUploadBytes;
        pending.uploadedBytes = 0;
        pending.uploadCpuNs = 0;
        pending.uploadGpuNs = 0;
        pending.uploadTimer.reset();
        datasetTiming_.requestToCpuReadyNs = pending.requestTimer.elapsedNs();

        NXT_LOG_INFO(Assets, Loaders,
                     "dataset upload start: id={} path={} state=uploading stage=upload dims={}x{}x{} "
                     "totalUploadBytes={} targetSize={} requestToCpuReady={:.3f}ms",
                     pending.id.value, metadata.sourcePath.string(), metadata.dims[0], metadata.dims[1],
                     metadata.dims[2], totalUploadBytes, renderer_.volumeTextureSize(),
                     nsToMs(datasetTiming_.requestToCpuReadyNs));
    }

    ++datasetTiming_.uploadFrames;

    while (pending.uploadedBytes < pending.totalUploadBytes) {
        if (budget.bytesLeft < kDatasetVolumeTexelBytes) {
            ++assetTotals_.uploadDeferred;
            ++assetTotals_.datasetUploadDeferred;
            return;
        }

        const std::uint64_t remaining = pending.totalUploadBytes - pending.uploadedBytes;
        const std::uint64_t budgetChunkBytes = std::min({budget.bytesLeft, remaining, kDatasetUploadChunkBytes});
        const std::uint64_t chunkVoxels = budgetChunkBytes / kDatasetVolumeTexelBytes;
        if (chunkVoxels == 0) {
            ++assetTotals_.uploadDeferred;
            ++assetTotals_.datasetUploadDeferred;
            return;
        }

        const std::size_t floatCount =
            static_cast<std::size_t>(chunkVoxels) * assets::dataset::kDatasetVolumeChannels;
        datasetScratch_.resize(floatCount);
        const std::uint64_t firstVoxel = pending.uploadedBytes / kDatasetVolumeTexelBytes;
        core::time::Timer mapTimer;
        const std::size_t mapped = assets::dataset::mapDatasetVolumeRange(
            *dataset, renderer_.volumeTextureSize(), firstVoxel, chunkVoxels, datasetScratch_);
        const std::uint64_t mapNs = mapTimer.elapsedNs();
        if (mapped != chunkVoxels) {
            ++assetTotals_.datasetFailed;
            ++assetTotals_.uploadDropped;
            failPendingDataset(assets::dataset::DatasetError{
                                   .code = assets::dataset::DatasetErrorCode::UploadFailed,
                                   .stage = assets::dataset::DatasetStage::Upload,
                               },
                               "dataset volume mapping failed");
            return;
        }

        core::time::Timer appendTimer;
        const nxt::renderer::VolumeUploadResult appended =
            renderer_.appendVolumeUpload(std::as_bytes(std::span{datasetScratch_}));
        const std::uint64_t appendNs = appendTimer.elapsedNs();
        if (!appended.ok || (appended.consumedBytes == 0)) {
            ++assetTotals_.datasetFailed;
            ++assetTotals_.uploadDropped;
            failPendingDataset(assets::dataset::DatasetError{
                                   .code = assets::dataset::DatasetErrorCode::UploadFailed,
                                   .stage = assets::dataset::DatasetStage::Upload,
                               },
                               "volume upload failed");
            return;
        }

        const std::uint64_t gpuCommitNs = appended.commitNs;
        const std::uint64_t appendCpuNs = (appendNs > gpuCommitNs) ? (appendNs - gpuCommitNs) : 0u;
        pending.uploadCpuNs += mapNs + appendCpuNs;
        pending.uploadGpuNs += gpuCommitNs;
        pending.uploadedBytes += appended.consumedBytes;
        budget.bytesLeft -= appended.consumedBytes;
        (void)datasetService_.markUploadProgress(pending.id, pending.uploadedBytes);

        if (appended.completed) {
            const assets::dataset::DatasetId id = pending.id;
            const std::string path{datasetService_.status(id).sourcePath};
            const std::uint64_t uploadedBytes = pending.uploadedBytes;
            datasetTiming_.requestToReadyNs = pending.requestTimer.elapsedNs();
            datasetTiming_.uploadNs = pending.uploadTimer.elapsedNs();
            datasetTiming_.uploadCpuNs = pending.uploadCpuNs;
            datasetTiming_.uploadGpuNs = pending.uploadGpuNs;
            const double uploadMs = nsToMs(datasetTiming_.uploadNs);
            const double requestToReadyMs = nsToMs(datasetTiming_.requestToReadyNs);
            (void)datasetService_.markReady(id);

            NXT_LOG_INFO(Assets, Loaders,
                         "dataset upload complete: id={} path={} state=ready stage=none progress=1.000 "
                         "readBytes={} uploadBytes={} upload={:.3f}ms requestToReady={:.3f}ms",
                         id.value, path, datasetService_.status(id).readBytes, uploadedBytes, uploadMs,
                         requestToReadyMs);
            NXT_LOG_INFO(Assets, Loaders,
                         "dataset timing: id={} requestLatency={:.3f}ms requestToCpuReady={:.3f}ms ready={:.3f}ms "
                         "upload={:.3f}ms uploadCpu={:.3f}ms uploadGpu={:.3f}ms uploadFrames={}",
                         id.value, nsToMs(datasetTiming_.requestLatencyNs),
                         nsToMs(datasetTiming_.requestToCpuReadyNs), requestToReadyMs, uploadMs,
                         nsToMs(datasetTiming_.uploadCpuNs), nsToMs(datasetTiming_.uploadGpuNs),
                         datasetTiming_.uploadFrames);

            ++assetTotals_.uploads;
            ++assetTotals_.datasetUploads;
            assetTotals_.uploadBytes += uploadedBytes;
            assetTotals_.datasetUploadBytes += uploadedBytes;

            // GPU 게시가 끝났으므로 CPU 사본과 요청 소유권을 즉시 정리한다.
            const assets::DatasetHandle handle = pending.handle;
            pendingDataset_.reset();
            (void)assetManager_.unload<assets::CpuDataset>(handle);
            return;
        }
    }
}

void AssetLoader::pumpTextures(UploadBudget& budget) {
    // 텍스처를 먼저 올린다. 씬에 색이 먼저 나타나고, 큰 메시 업로드는 다음
    // 프레임으로 밀린다.
    for (std::size_t index = 0; index < pendingTextures_.size();) {
        PendingTexture& pending = pendingTextures_[index];
        const std::optional<assets::AssetState> state = assetManager_.state<assets::CpuImage>(pending.handle);

        if (!state) {
            // 요청이 unload됐다. 예약 GPU 슬롯도 정리한다.
            ++assetTotals_.uploadDropped;
            renderer_.destroyTexture(pending.gpu);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state == assets::AssetState::Failed) {
            // no_texture_reference는 정상적인 단색 대체이므로 dropped로 세지 않는다.
            const std::optional<assets::texture::TextureError> error =
                assetManager_.error<assets::CpuImage>(pending.handle);
            if (!error || (*error != assets::texture::TextureError::NoTextureReference)) {
                ++assetTotals_.uploadDropped;
            }
            renderer_.destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state != assets::AssetState::CpuReady) {
            ++index;
            continue;
        }

        if (budget.uploadsLeft == 0) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        const assets::CpuImage* image = assetManager_.resolve<assets::CpuImage>(pending.handle);
        if (image == nullptr) {
            ++index;
            continue;
        }

        const nxt::graphics::rhi::Format format = (image->format == assets::texture::TexturePixelFormat::Rgba8Linear)
                                                      ? nxt::graphics::rhi::Format::R8G8B8A8Unorm
                                                      : nxt::graphics::rhi::Format::R8G8B8A8Srgb;

        const renderer::TextureUploadData uploadData{
            .pixels = std::as_bytes(std::span{image->pixels}),
            .width = image->width,
            .height = image->height,
            .format = format,
        };

        // 단일 자원의 절대 상한이다. 넘으면 분할하지 않고 명시적으로 실패시킨다.
        const renderer::TextureUploadPlan hardLimit = renderer::planTextureUpload(uploadData, uploadBytesPerFrame_);
        if (!hardLimit.ok()) {
            NXT_LOG_ERROR(Renderer, Texture, "texture upload limit exceeded: error={} path={}",
                          static_cast<int>(hardLimit.error), assetManager_.path<assets::CpuImage>(pending.handle));
            ++assetTotals_.uploadDropped;
            renderer_.destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        // 이번 프레임 예산이 모자라면 다음 프레임으로 미룬다.
        if (hardLimit.stagingBytes > budget.bytesLeft) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        const core::time::Timestamp uploadStart = core::time::now();
        const bool uploaded = renderer_.fillTexture(pending.gpu, uploadData);
        const std::uint64_t uploadNs = (core::time::now() - uploadStart).ns();
        if (!uploaded) {
            // fillTexture()가 예약 슬롯을 이미 정리했다. CPU 요청만 해제한다.
            NXT_LOG_ERROR(Renderer, Texture, "texture upload failed: path={}",
                          assetManager_.path<assets::CpuImage>(pending.handle));
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        textureBindings_.push_back(TextureBinding{.cpu = pending.handle, .gpu = pending.gpu});

        if (assetManager_.ownershipOf<assets::CpuImage>(pending.handle) == assets::AssetOwnership::Scene) {
            sceneOwnedGpuTextures_.push_back(pending.gpu);
        }

        NXT_LOG_INFO(Assets, Loaders,
                     "texture upload timing: handle={} path={} staging={}B mips={} upload={:.3f}ms "
                     "requestToGpuReady={:.3f}ms",
                     pending.handle.index(), assetManager_.path<assets::CpuImage>(pending.handle),
                     hardLimit.stagingBytes, hardLimit.mipLevels, nsToMs(uploadNs),
                     nsToMs(pending.requestTimer.elapsedNs()));

        budget.bytesLeft -= hardLimit.stagingBytes;
        --budget.uploadsLeft;
        ++assetTotals_.uploads;
        ++assetTotals_.textureUploads;
        assetTotals_.uploadBytes += hardLimit.stagingBytes;

        // GPU 게시가 끝났으므로 CPU 사본과 요청 소유권을 즉시 정리한다.
        (void)assetManager_.unload<assets::CpuImage>(pending.handle);
        pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

void AssetLoader::pumpMeshes(UploadBudget& budget) {
    // 메시 업로드는 기존 경로를 유지한다.
    for (std::size_t index = 0; index < pendingMeshes_.size();) {
        PendingMesh& pending = pendingMeshes_[index];
        const std::optional<assets::AssetState> state = assetManager_.state<assets::CpuMesh>(pending.handle);

        if (!state) {
            ++assetTotals_.uploadDropped;
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state == assets::AssetState::Failed) {
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        if (*state != assets::AssetState::CpuReady) {
            ++index;
            continue;
        }

        if (budget.uploadsLeft == 0) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        const assets::CpuMesh* mesh = assetManager_.resolve<assets::CpuMesh>(pending.handle);
        if (mesh == nullptr) {
            ++index;
            continue;
        }

        const renderer::MeshUploadData uploadData{
            .vertices = std::as_bytes(std::span{mesh->vertices}),
            .vertexStride = static_cast<std::uint32_t>(sizeof(assets::CpuVertex)),
            .indices = mesh->indices,
        };

        // 단일 자원의 절대 상한이다. 넘으면 분할하지 않고 명시적으로 실패시킨다.
        const renderer::MeshUploadPlan hardLimit = renderer::planMeshUpload(uploadData, uploadBytesPerFrame_);
        if (!hardLimit.ok()) {
            NXT_LOG_ERROR(Renderer, Mesh, "mesh upload limit exceeded: error={} path={}",
                          static_cast<int>(hardLimit.error), assetManager_.path<assets::CpuMesh>(pending.handle));
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        // 이번 프레임 예산이 모자라면 다음 프레임으로 미룬다.
        if (hardLimit.layout.stagingBytes > budget.bytesLeft) {
            ++assetTotals_.uploadDeferred;
            ++index;
            continue;
        }

        // upload()가 fence를 기다린 뒤 반환하므로, 이 시점은 GPU 완료 후이다.
        const core::time::Timestamp uploadStart = core::time::now();
        const renderer::MeshHandle gpuMesh = renderer_.createMesh(uploadData);
        const std::uint64_t uploadNs = (core::time::now() - uploadStart).ns();
        if (!gpuMesh.valid()) {
            NXT_LOG_ERROR(Renderer, Mesh, "mesh upload failed: path={}",
                          assetManager_.path<assets::CpuMesh>(pending.handle));
            ++assetTotals_.uploadDropped;
            (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
            pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }

        const math::Mat4 meshTransform = columnMajorMat4(mesh->transform);
        const math::Mat4 worldTransform =
            transformEnabled_ ? (pending.placement.transform * meshTransform) : meshTransform;
        const math::Aabb worldBounds = math::transformed(cpuBoundsToAabb(mesh->bounds), worldTransform);
        world_.add(makeSceneProxy(pending.placement, worldTransform, worldBounds, gpuMesh,
                                  pending.materialSnapshot));

        if (assetManager_.ownershipOf<assets::CpuMesh>(pending.handle) == assets::AssetOwnership::Scene) {
            sceneOwnedGpuMeshes_.push_back(gpuMesh);
        }

        NXT_LOG_INFO(Assets, Loaders,
                     "mesh upload timing: handle={} path={} staging={}B vertex={}B index={}B upload={:.3f}ms "
                     "requestToGpuReady={:.3f}ms",
                     pending.handle.index(), assetManager_.path<assets::CpuMesh>(pending.handle),
                     hardLimit.layout.stagingBytes, hardLimit.layout.vertexBytes, hardLimit.layout.indexBytes,
                     nsToMs(uploadNs), nsToMs(pending.requestTimer.elapsedNs()));

        budget.bytesLeft -= hardLimit.layout.stagingBytes;
        --budget.uploadsLeft;
        ++assetTotals_.uploads;
        ++assetTotals_.meshUploads;
        assetTotals_.uploadBytes += hardLimit.layout.stagingBytes;

        // GPU 게시가 끝났으므로 CPU 사본과 요청 소유권을 즉시 정리한다.
        (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
        pendingMeshes_.erase(pendingMeshes_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

void AssetLoader::unloadMesh(assets::MeshHandle handle) noexcept {
    (void)assetManager_.unload<assets::CpuMesh>(handle);
}

void AssetLoader::unloadTexture(assets::TextureHandle handle) noexcept {
    (void)assetManager_.unload<assets::CpuImage>(handle);
}

void AssetLoader::cancelPendingSceneWork() noexcept {
    // 텍스처: Scene 소유만 취소한다. App 소유는 씬 수명과 무관한 공유 자산이므로
    // 계속 로딩해 새 씬에서 다시 쓸 수 있게 둔다.
    for (std::size_t index = 0; index < pendingTextures_.size();) {
        PendingTexture& pending = pendingTextures_[index];
        if (assetManager_.ownershipOf<assets::CpuImage>(pending.handle) == assets::AssetOwnership::Scene) {
            renderer_.destroyTexture(pending.gpu);
            (void)assetManager_.unload<assets::CpuImage>(pending.handle);
            pendingTextures_.erase(pendingTextures_.begin() + static_cast<std::ptrdiff_t>(index));
            continue;
        }
        ++index;
    }

    // 메시: SceneProxy에 놓일 위치(placement)가 이미 사라진 씬의 것이므로 소유권과
    // 무관하게 모두 취소한다. 남겨 두면 다음 pump()가 새 World에 유령 물체를 더한다.
    for (const PendingMesh& pending : pendingMeshes_) {
        (void)assetManager_.unload<assets::CpuMesh>(pending.handle);
    }
    pendingMeshes_.clear();
}

void AssetLoader::releaseSceneTextureBindings(std::span<const assets::TextureHandle> sceneTextures) noexcept {
    if (sceneTextures.empty() || textureBindings_.empty()) {
        return;
    }

    std::erase_if(textureBindings_, [sceneTextures](const TextureBinding& binding) {
        return std::find(sceneTextures.begin(), sceneTextures.end(), binding.cpu) != sceneTextures.end();
    });
}

void AssetLoader::unloadSceneGpu(std::optional<std::uint32_t> frameIndex) noexcept {
    for (const renderer::MeshHandle& handle : sceneOwnedGpuMeshes_) {
        renderer_.destroyMeshDeferred(handle, frameIndex);
    }
    sceneOwnedGpuMeshes_.clear();

    for (const renderer::TextureHandle& handle : sceneOwnedGpuTextures_) {
        renderer_.destroyTextureDeferred(handle, frameIndex);
    }
    sceneOwnedGpuTextures_.clear();
}

void AssetLoader::setSceneGeneration(uint32_t gen) noexcept {
    // 실제 stale 판정은 AsyncAssetLoader의 pump()가 한다. 여기서 전달하지 않으면
    // 새 세대로 요청한 완료까지 모두 stale로 폐기된다 (2-C3/2-C5).
    if (assetLoader_) {
        assetLoader_->setCurrentSceneGeneration(gen);
    }
}

const AssetLoader::AssetTotals& AssetLoader::totals() const noexcept {
    return assetTotals_;
}

void AssetLoader::clearTotals() noexcept {
    assetTotals_ = {};
    peakDatasetCpuBytes_ = 0;
}

std::size_t AssetLoader::workerCount() const noexcept {
    return assetLoader_ ? assetLoader_->workerCount() : 0;
}

} // namespace nxt::engine
