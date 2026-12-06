#include <algorithm>
#include <nxt/assets/async_mesh_loader.hpp>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <thread>
#include <utility>

namespace nxt::assets {

AsyncMeshLoader::AsyncMeshLoader(AssetManager& manager, AsyncLoadConfig config, ParseFunction parse)
    : manager_(manager),
      config_(std::move(config)),
      parse_(std::move(parse)),
      scheduler_((config_.workerCount == 0) ? 1 : config_.workerCount, config_.jobQueueCapacity),
      events_(config_.eventCapacity) {
    NXT_ASSERT_MSG(config_.inFlightLimit > 0, "로딩 in-flight 한도는 1 이상이어야 한다.");
    NXT_ASSERT_MSG(config_.jobQueueCapacity >= config_.inFlightLimit,
                   "로딩 잡 큐 용량은 in-flight 한도 이상이어야 한다.");
    NXT_ASSERT_MSG(config_.eventCapacity > config_.inFlightLimit,
                   "완료 이벤트 큐 용량은 in-flight 한도보다 커야 한다(무손실 게시).");

    const bool registered = dispatcher_.addHandler<MeshLoadCompleted>(
        [this](const MeshLoadCompleted& completed) { onCompleted(completed); });
    NXT_ASSERT(registered);
    (void)registered;
}

AsyncMeshLoader::~AsyncMeshLoader() {
    stop();
    join();
    // pump하지 않은 PendingLoad는 여기서 버린다. AssetManager가 먼저 파괴되면 안 된다.
}

void AsyncMeshLoader::start() {
    NXT_ASSERT(!started_);
    scheduler_.start(threadSource_);
    started_ = true;
    accepting_ = true;
    NXT_LOG_DEBUG(Assets, Loaders, "async mesh loader started: workers={} inFlight={}", scheduler_.workerCount(),
                  config_.inFlightLimit);
}

void AsyncMeshLoader::stop() noexcept {
    accepting_ = false;
    if (!started_) {
        return;
    }
    scheduler_.stop();
}

void AsyncMeshLoader::join() {
    if (!started_) {
        return;
    }
    scheduler_.join();
    started_ = false;
}

MeshHandle AsyncMeshLoader::request(std::string path) {
    NXT_ASSERT(started_);
    if (!accepting_ || (inFlight_ >= config_.inFlightLimit)) {
        return MeshHandle::invalid();
    }

    MeshHandle handle = manager_.request(std::move(path));
    if (!handle.valid()) {
        return MeshHandle::invalid();
    }

    if (!manager_.beginLoad(handle)) {
        const bool unloaded = manager_.unload(handle);
        NXT_ASSERT(unloaded);
        (void)unloaded;
        return MeshHandle::invalid();
    }

    ++inFlight_;
    submit(handle, std::string{manager_.path(handle)});
    return handle;
}

void AsyncMeshLoader::submit(MeshHandle handle, std::string path) {
    auto pending = std::make_shared<PendingLoad>();
    pending->handle = handle;
    pending_.push_back(pending);

    scheduler_.submit([this, pending, path = std::move(path)] {
        gltf::GltfLoadResult loaded =
            parse_ ? parse_(path) : gltf::loadGltfFile(config_.contentRoot, path);

        if (loaded.ok()) {
            pending->mesh = std::move(loaded.mesh);
        } else {
            pending->error = loaded.error;
        }

        const event::Event completed = event::makeEvent(
            MeshLoadCompleted{.handle = pending->handle, .error = pending->error});

        while (!events_.publish(completed)) {
            std::this_thread::yield();
        }
    });
}

void AsyncMeshLoader::onCompleted(const MeshLoadCompleted& completed) noexcept {
    const auto found = std::find_if(pending_.begin(), pending_.end(),
                                    [&completed](const std::shared_ptr<PendingLoad>& load) {
                                        return load->handle == completed.handle;
                                    });
    if (found == pending_.end()) {
        ++frameStats_.stale;
        return;
    }

    const std::shared_ptr<PendingLoad> load = std::move(*found);
    pending_.erase(found);
    NXT_ASSERT(inFlight_ > 0);
    --inFlight_;

    if (completed.error != gltf::GltfError::None) {
        if (manager_.fail(completed.handle, completed.error)) {
            ++frameStats_.failed;
        } else {
            ++frameStats_.stale;
        }
        return;
    }

    if (manager_.complete(completed.handle, std::move(load->mesh))) {
        ++frameStats_.completed;
    } else {
        ++frameStats_.stale;
    }
}

AsyncLoadFrameStats AsyncMeshLoader::pump() {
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