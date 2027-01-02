#include <algorithm>
#include <nxt/assets/loading/async_asset_loader.hpp>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/time/timer.hpp>
#include <thread>
#include <utility>

namespace nxt::assets {

namespace {

constexpr double nsToMs(std::uint64_t ns) noexcept {
    return static_cast<double>(ns) / 1.0e6;
}

} // namespace

AsyncAssetLoader::AsyncAssetLoader(AssetManager& manager, AsyncLoadConfig config, MeshParseFunction meshParse,
                                   TextureParseFunction textureParse, DatasetParseFunction datasetParse)
    : manager_(manager),
      config_(std::move(config)),
      meshParse_(std::move(meshParse)),
      textureParse_(std::move(textureParse)),
      datasetParse_(std::move(datasetParse)),
      scheduler_((config_.workerCount == 0) ? 1 : config_.workerCount, config_.jobQueueCapacity),
      events_(config_.eventCapacity) {
    NXT_ASSERT_MSG(config_.inFlightLimit > 0, "로딩 in-flight 한도는 1 이상이어야 한다.");
    NXT_ASSERT_MSG(config_.jobQueueCapacity >= (3 * config_.inFlightLimit),
                   "로딩 잡 큐 용량은 메시·텍스처·데이터셋 in-flight 한도 합 이상이어야 한다.");
    NXT_ASSERT_MSG(config_.eventCapacity > (3 * config_.inFlightLimit),
                   "완료 이벤트 큐 용량은 메시·텍스처·데이터셋 in-flight 한도 합보다 커야 한다(무손실 게시).");

    const bool meshRegistered = dispatcher_.addHandler<MeshLoadCompleted>(
        [this](const MeshLoadCompleted& completed) { onMeshCompleted(completed); });
    NXT_ASSERT(meshRegistered);
    (void)meshRegistered;

    const bool textureRegistered = dispatcher_.addHandler<TextureLoadCompleted>(
        [this](const TextureLoadCompleted& completed) { onTextureCompleted(completed); });
    NXT_ASSERT(textureRegistered);
    (void)textureRegistered;

    const bool datasetRegistered = dispatcher_.addHandler<DatasetLoadCompleted>(
        [this](const DatasetLoadCompleted& completed) { onDatasetCompleted(completed); });
    NXT_ASSERT(datasetRegistered);
    (void)datasetRegistered;
}

AsyncAssetLoader::~AsyncAssetLoader() {
    stop();
    join();
    // pump하지 않은 Pending * Load는 여기서 버린다. AssetManager가 먼저 파괴되면 안 된다.
}

void AsyncAssetLoader::start() {
    NXT_ASSERT(!started_);
    scheduler_.start(threadSource_);
    started_ = true;
    accepting_ = true;
    NXT_LOG_DEBUG(Assets, Loaders, "async asset loader started: workers={} inFlightPerType={}",
                  scheduler_.workerCount(), config_.inFlightLimit);
}

void AsyncAssetLoader::stop() noexcept {
    accepting_ = false;
    if (!started_) {
        return;
    }
    scheduler_.stop();
}

void AsyncAssetLoader::join() {
    if (!started_) {
        return;
    }

    core::time::Timer timer;
    scheduler_.join();
    started_ = false;
    accepting_ = false;

    // 완료를 기다리는 결과는 반영하지 않고 버린다.
    // AssetManager 항목은 소유자(Engine)가 unload()로 정리한다.
    const std::size_t discardedMeshes = pendingMeshes_.size();
    for (const std::shared_ptr<PendingMeshLoad>& load : pendingMeshes_) {
        if (load->error == gltf::GltfError::None) {
            continue;
        }
        NXT_LOG_WARN(Assets, Loaders, "discarding failed mesh load: handle={} path={} error={} category={} detail={}",
                     load->handle.index(), manager_.path<CpuMesh>(load->handle), gltf::toString(load->error),
                     gltf::toString(gltf::categoryOf(load->error)), load->detail);
    }
    pendingMeshes_.clear();
    meshInFlight_ = 0;

    const std::size_t discardedTextures = pendingTextures_.size();
    for (const std::shared_ptr<PendingTextureLoad>& load : pendingTextures_) {
        if (load->error == texture::TextureError::None) {
            continue;
        }
        if (load->error == texture::TextureError::NoTextureReference) {
            NXT_LOG_INFO(Assets, Loaders, "discarding unreferenced texture load: handle={} path={}",
                         load->handle.index(), manager_.path<CpuImage>(load->handle));
            continue;
        }
        NXT_LOG_WARN(Assets, Loaders,
                     "discarding failed texture load: handle={} path={} error={} category={} detail={}",
                     load->handle.index(), manager_.path<CpuImage>(load->handle), texture::toString(load->error),
                     texture::toString(texture::categoryOf(load->error)), load->detail);
    }
    pendingTextures_.clear();
    textureInFlight_ = 0;

    const std::size_t discardedDatasets = pendingDatasets_.size();
    for (const std::shared_ptr<PendingDatasetLoad>& load : pendingDatasets_) {
        if (load->error.ok()) {
            continue;
        }
        NXT_LOG_WARN(Assets, Loaders,
                     "discarding failed dataset load: handle={} path={} error={} category={} detail={}",
                     load->handle.index(), manager_.path<CpuDataset>(load->handle),
                     dataset::toString(load->error.code), dataset::toString(dataset::categoryOf(load->error.code)),
                     load->detail);
    }
    pendingDatasets_.clear();
    datasetInFlight_ = 0;

    // 이미 게시된 완료 이벤트도 비운다. worker가 모두 끝났으므로 경쟁이 없다.
    const event::EventFrameStats drained = events_.consumeAvailable(dispatcher_);
    frameStats_ = {};

    NXT_LOG_INFO(Assets, Loaders,
                 "async asset loader joined: discardedMeshes={} discardedTextures={} discardedDatasets={} "
                 "drained={} wait={:.3f}ms",
                 discardedMeshes, discardedTextures, discardedDatasets, drained.processed, nsToMs(timer.elapsedNs()));
}

MeshHandle AsyncAssetLoader::requestMesh(std::string path, uint32_t sceneGeneration) {
    NXT_ASSERT(started_);
    if (!accepting_ || (meshInFlight_ >= config_.inFlightLimit)) {
        return MeshHandle::invalid();
    }

    MeshHandle handle = manager_.request<CpuMesh>(std::move(path));
    if (!handle.valid()) {
        return MeshHandle::invalid();
    }

    if (!manager_.beginLoad<CpuMesh>(handle)) {
        const bool unloaded = manager_.unload<CpuMesh>(handle);
        NXT_ASSERT(unloaded);
        (void)unloaded;
        return MeshHandle::invalid();
    }

    ++meshInFlight_;
    submitMesh(handle, std::string{manager_.path<CpuMesh>(handle)}, sceneGeneration);
    return handle;
}

TextureHandle AsyncAssetLoader::requestTexture(std::string path, uint32_t sceneGeneration) {
    NXT_ASSERT(started_);
    if (!accepting_ || (textureInFlight_ >= config_.inFlightLimit)) {
        return TextureHandle::invalid();
    }

    TextureHandle handle = manager_.request<CpuImage>(std::move(path));
    if (!handle.valid()) {
        return TextureHandle::invalid();
    }

    if (!manager_.beginLoad<CpuImage>(handle)) {
        const bool unloaded = manager_.unload<CpuImage>(handle);
        NXT_ASSERT(unloaded);
        (void)unloaded;
        return TextureHandle::invalid();
    }

    ++textureInFlight_;
    submitTexture(handle, std::string{manager_.path<CpuImage>(handle)}, sceneGeneration);
    return handle;
}

DatasetHandle AsyncAssetLoader::requestDataset(std::string path, uint32_t sceneGeneration) {
    NXT_ASSERT(started_);
    if (!accepting_ || (datasetInFlight_ >= config_.inFlightLimit)) {
        return DatasetHandle::invalid();
    }

    DatasetHandle handle = manager_.request<CpuDataset>(std::move(path));
    if (!handle.valid()) {
        return DatasetHandle::invalid();
    }

    if (!manager_.beginLoad<CpuDataset>(handle)) {
        const bool unloaded = manager_.unload<CpuDataset>(handle);
        NXT_ASSERT(unloaded);
        (void)unloaded;
        return DatasetHandle::invalid();
    }

    ++datasetInFlight_;
    submitDataset(handle, std::string{manager_.path<CpuDataset>(handle)}, sceneGeneration);
    return handle;
}

void AsyncAssetLoader::submitMesh(MeshHandle handle, std::string path, uint32_t sceneGeneration) {
    auto pending = std::make_shared<PendingMeshLoad>();
    pending->handle = handle;
    pending->requestedAt = core::time::now();
    pending->sceneGeneration = sceneGeneration;
    pendingMeshes_.push_back(pending);

    scheduler_.submit([this, pending, path = std::move(path)] {
        pending->parseStartedAt = core::time::now();
        gltf::GltfLoadResult loaded = meshParse_ ? meshParse_(path) : gltf::loadGltfFile(config_.contentRoot, path);
        pending->parseFinishedAt = core::time::now();

        pending->readNs = loaded.readNs;
        pending->parseNs = loaded.parseNs;
        if (loaded.ok()) {
            pending->mesh = std::move(loaded.mesh);
        } else {
            pending->error = loaded.error;
            pending->detail = std::move(loaded.detail);
        }

        const event::Event completed = event::makeEvent(MeshLoadCompleted{
            .handle = pending->handle, .error = pending->error, .sceneGeneration = pending->sceneGeneration});

        while (!events_.publish(completed)) {
            std::this_thread::yield();
        }
    });
}

void AsyncAssetLoader::submitTexture(TextureHandle handle, std::string path, uint32_t sceneGeneration) {
    auto pending = std::make_shared<PendingTextureLoad>();
    pending->handle = handle;
    pending->requestedAt = core::time::now();
    pending->sceneGeneration = sceneGeneration;
    pendingTextures_.push_back(pending);

    scheduler_.submit([this, pending, path = std::move(path)] {
        pending->parseStartedAt = core::time::now();
        gltf::TextureLoadResult loaded =
            textureParse_ ? textureParse_(path) : gltf::loadGltfTexture(config_.contentRoot, path);
        pending->parseFinishedAt = core::time::now();

        pending->readNs = loaded.readNs;
        pending->decodeNs = loaded.decodeNs;
        if (loaded.ok()) {
            pending->image = std::move(loaded.image);
            pending->samplerIndex = loaded.samplerIndex;
        } else {
            pending->error = loaded.error;
            pending->detail = std::move(loaded.detail);
        }

        const event::Event completed = event::makeEvent(TextureLoadCompleted{
            .handle = pending->handle, .error = pending->error, .sceneGeneration = pending->sceneGeneration});

        while (!events_.publish(completed)) {
            std::this_thread::yield();
        }
    });
}

void AsyncAssetLoader::submitDataset(DatasetHandle handle, std::string path, uint32_t sceneGeneration) {
    auto pending = std::make_shared<PendingDatasetLoad>();
    pending->handle = handle;
    pending->requestedAt = core::time::now();
    pending->sceneGeneration = sceneGeneration;
    pendingDatasets_.push_back(pending);

    scheduler_.submit([this, pending, path = std::move(path)] {
        pending->parseStartedAt = core::time::now();
        dataset::DatasetParseResult loaded;
        if (datasetParse_) {
            loaded = datasetParse_(path);
        } else {
            loaded = dataset::loadDatasetFile(std::filesystem::path{path});
        }
        pending->parseFinishedAt = core::time::now();

        pending->readNs = loaded.readNs;
        pending->parseNs = loaded.parseNs;
        if (loaded.ok()) {
            pending->dataset = std::move(loaded.dataset);
        } else {
            pending->error = loaded.error;
            pending->detail = std::move(loaded.detail);
        }

        const event::Event completed = event::makeEvent(DatasetLoadCompleted{
            .handle = pending->handle, .error = pending->error, .sceneGeneration = pending->sceneGeneration});

        while (!events_.publish(completed)) {
            std::this_thread::yield();
        }
    });
}

void AsyncAssetLoader::onMeshCompleted(const MeshLoadCompleted& completed) noexcept {
    const auto found = std::find_if(
        pendingMeshes_.begin(), pendingMeshes_.end(),
        [&completed](const std::shared_ptr<PendingMeshLoad>& load) { return load->handle == completed.handle; });
    if (found == pendingMeshes_.end()) {
        ++frameStats_.stale;
        return;
    }

    const std::shared_ptr<PendingMeshLoad> load = std::move(*found);
    pendingMeshes_.erase(found);
    NXT_ASSERT(meshInFlight_ > 0);
    --meshInFlight_;

    // 세대 0은 "씬에 묶이지 않은 공유 자산"이다. 씬 전환과 무관하게 완료를 반영한다.
    if ((completed.sceneGeneration != 0) && (completed.sceneGeneration != currentSceneGeneration_)) {
        ++frameStats_.stale;
        return;
    }

    const core::time::Timestamp now = core::time::now();
    const std::uint64_t requestToCpuReadyNs = load->requestedAt ? (now - *load->requestedAt).ns() : 0;
    const std::uint64_t queueNs =
        (load->requestedAt && load->parseStartedAt) ? (*load->parseStartedAt - *load->requestedAt).ns() : 0;
    const std::uint64_t publishNs = load->parseFinishedAt ? (now - *load->parseFinishedAt).ns() : 0;

    if (completed.error != gltf::GltfError::None) {
        if (manager_.fail<CpuMesh>(completed.handle, completed.error)) {
            NXT_LOG_ERROR(
                Assets, Loaders, "mesh load failed: handle={} path={} error={} category={} detail={} request={:.3f}ms",
                completed.handle.index(), manager_.path<CpuMesh>(completed.handle), gltf::toString(completed.error),
                gltf::toString(gltf::categoryOf(completed.error)), load->detail, nsToMs(requestToCpuReadyNs));
            ++frameStats_.failed;
            ++frameStats_.meshFailed;
        } else {
            ++frameStats_.stale;
        }
        return;
    }

    if (manager_.complete<CpuMesh>(completed.handle, std::move(load->mesh))) {
        NXT_LOG_INFO(Assets, Loaders,
                     "mesh load timing: handle={} path={} queue={:.3f}ms read={:.3f}ms parse={:.3f}ms "
                     "publish={:.3f}ms requestToCpuReady={:.3f}ms",
                     completed.handle.index(), manager_.path<CpuMesh>(completed.handle), nsToMs(queueNs),
                     nsToMs(load->readNs), nsToMs(load->parseNs), nsToMs(publishNs), nsToMs(requestToCpuReadyNs));
        ++frameStats_.completed;
        ++frameStats_.meshCompleted;
    } else {
        ++frameStats_.stale;
    }
}

void AsyncAssetLoader::onTextureCompleted(const TextureLoadCompleted& completed) noexcept {
    const auto found = std::find_if(
        pendingTextures_.begin(), pendingTextures_.end(),
        [&completed](const std::shared_ptr<PendingTextureLoad>& load) { return load->handle == completed.handle; });
    if (found == pendingTextures_.end()) {
        ++frameStats_.stale;
        return;
    }

    const std::shared_ptr<PendingTextureLoad> load = std::move(*found);
    pendingTextures_.erase(found);
    NXT_ASSERT(textureInFlight_ > 0);
    --textureInFlight_;

    // 세대 0은 "씬에 묶이지 않은 공유 자산"이다. 씬 전환과 무관하게 완료를 반영한다.
    if ((completed.sceneGeneration != 0) && (completed.sceneGeneration != currentSceneGeneration_)) {
        ++frameStats_.stale;
        return;
    }

    const core::time::Timestamp now = core::time::now();
    const std::uint64_t requestToCpuReadyNs = load->requestedAt ? (now - *load->requestedAt).ns() : 0;
    const std::uint64_t queueNs =
        (load->requestedAt && load->parseStartedAt) ? (*load->parseStartedAt - *load->requestedAt).ns() : 0;
    const std::uint64_t publishNs = load->parseFinishedAt ? (now - *load->parseFinishedAt).ns() : 0;

    if (completed.error != texture::TextureError::None) {
        if (manager_.fail<CpuImage>(completed.handle, completed.error)) {
            if (completed.error == texture::TextureError::NoTextureReference) {
                NXT_LOG_INFO(Assets, Loaders, "texture not referenced: handle={} path={} detail={} request={:.3f}ms",
                             completed.handle.index(), manager_.path<CpuImage>(completed.handle), load->detail,
                             nsToMs(requestToCpuReadyNs));
                ++frameStats_.textureUnreferenced;
            } else {
                NXT_LOG_ERROR(Assets, Loaders,
                              "texture load failed: handle={} path={} error={} category={} detail={} request={:.3f}ms",
                              completed.handle.index(), manager_.path<CpuImage>(completed.handle),
                              texture::toString(completed.error),
                              texture::toString(texture::categoryOf(completed.error)), load->detail,
                              nsToMs(requestToCpuReadyNs));
                ++frameStats_.failed;
                ++frameStats_.textureFailed;
            }
        } else {
            ++frameStats_.stale;
        }
        return;
    }

    if (manager_.complete<CpuImage>(completed.handle, std::move(load->image))) {
        NXT_LOG_INFO(Assets, Loaders,
                     "texture load timing: handle={} path={} sampler={} queue={:.3f}ms read={:.3f}ms "
                     "decode={:.3f}ms publish={:.3f}ms requestToCpuReady={:.3f}ms",
                     completed.handle.index(), manager_.path<CpuImage>(completed.handle), load->samplerIndex,
                     nsToMs(queueNs), nsToMs(load->readNs), nsToMs(load->decodeNs), nsToMs(publishNs),
                     nsToMs(requestToCpuReadyNs));
        ++frameStats_.completed;
        ++frameStats_.textureCompleted;
    } else {
        ++frameStats_.stale;
    }
}

void AsyncAssetLoader::onDatasetCompleted(const DatasetLoadCompleted& completed) noexcept {
    const auto found = std::find_if(
        pendingDatasets_.begin(), pendingDatasets_.end(),
        [&completed](const std::shared_ptr<PendingDatasetLoad>& load) { return load->handle == completed.handle; });
    if (found == pendingDatasets_.end()) {
        ++frameStats_.stale;
        return;
    }

    const std::shared_ptr<PendingDatasetLoad> load = std::move(*found);
    pendingDatasets_.erase(found);
    NXT_ASSERT(datasetInFlight_ > 0);
    --datasetInFlight_;

    // 세대 0은 "씬에 묶이지 않은 공유 자산"이다. 데이터셋 요청은 기본적으로 세대 0을 쓴다.
    if ((completed.sceneGeneration != 0) && (completed.sceneGeneration != currentSceneGeneration_)) {
        ++frameStats_.stale;
        return;
    }

    const core::time::Timestamp now = core::time::now();
    const std::uint64_t requestToCpuReadyNs = load->requestedAt ? (now - *load->requestedAt).ns() : 0;
    const std::uint64_t queueNs =
        (load->requestedAt && load->parseStartedAt) ? (*load->parseStartedAt - *load->requestedAt).ns() : 0;
    const std::uint64_t publishNs = load->parseFinishedAt ? (now - *load->parseFinishedAt).ns() : 0;

    if (!completed.error.ok()) {
        if (manager_.fail<CpuDataset>(completed.handle, completed.error)) {
            NXT_LOG_ERROR(Assets, Loaders,
                          "dataset load failed: handle={} path={} error={} category={} detail={} request={:.3f}ms",
                          completed.handle.index(), manager_.path<CpuDataset>(completed.handle),
                          dataset::toString(completed.error.code),
                          dataset::toString(dataset::categoryOf(completed.error.code)), load->detail,
                          nsToMs(requestToCpuReadyNs));
            ++frameStats_.failed;
            ++frameStats_.datasetFailed;
        } else {
            ++frameStats_.stale;
        }
        return;
    }

    if (manager_.complete<CpuDataset>(completed.handle, std::move(load->dataset))) {
        NXT_LOG_INFO(Assets, Loaders,
                     "dataset load timing: handle={} path={} queue={:.3f}ms read={:.3f}ms parse={:.3f}ms "
                     "publish={:.3f}ms requestToCpuReady={:.3f}ms",
                     completed.handle.index(), manager_.path<CpuDataset>(completed.handle), nsToMs(queueNs),
                     nsToMs(load->readNs), nsToMs(load->parseNs), nsToMs(publishNs), nsToMs(requestToCpuReadyNs));
        ++frameStats_.completed;
        ++frameStats_.datasetCompleted;
    } else {
        ++frameStats_.stale;
    }
}

AsyncLoadFrameStats AsyncAssetLoader::pump() {
    NXT_ASSERT(started_);

    const event::EventFrameStats frames = events_.consumeAvailable(dispatcher_);
    NXT_ASSERT_MSG(frames.dispatched == frames.processed,
                   "등록되지 않은 로딩 완료 이벤트가 있다. Dispatcher 등록을 확인한다.");

    frameStats_.events += frames.processed;
    const AsyncLoadFrameStats result = frameStats_;
    frameStats_ = {};
    return result;
}

} // namespace nxt::assets
