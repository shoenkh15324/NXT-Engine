#include <algorithm>
#include <nxt/assets/async_mesh_loader.hpp>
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

    core::time::Timer timer;
    scheduler_.join();
    started_ = false;
    accepting_ = false;

    // 완료를 기다리는 결과는 반영하지 않고 버린다.
    // AssetManager 항목은 소유자(Engine)가 unload()로 정리한다.
    const std::size_t discarded = pending_.size();
    for (const std::shared_ptr<PendingLoad>& load : pending_) {
        // 아직 pump되지 않은 실패는 여기서 원인을 남긴다. 그냥 버리면 종료 시
        // 오류 보고가 사라지기 때문이다.
        if (load->error == gltf::GltfError::None) {
            continue;
        }
        NXT_LOG_WARN(Assets, Loaders, "discarding failed load: handle={} path={} error={} category={} detail={}",
                     load->handle.index(), manager_.path<CpuMesh>(load->handle), gltf::toString(load->error),
                     gltf::toString(gltf::categoryOf(load->error)), load->detail);
    }
    pending_.clear();
    inFlight_ = 0;

    // 이미 게시된 완료 이벤트도 비운다. worker가 모두 끝났으므로 경쟁이 없다.
    const event::EventFrameStats drained = events_.consumeAvailable(dispatcher_);
    frameStats_ = {};

    NXT_LOG_INFO(Assets, Loaders, "async mesh loader joined: discarded={} drained={} wait={:.3f}ms", discarded,
                 drained.processed, nsToMs(timer.elapsedNs()));
}

MeshHandle AsyncMeshLoader::request(std::string path) {
    NXT_ASSERT(started_);
    if (!accepting_ || (inFlight_ >= config_.inFlightLimit)) {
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

    ++inFlight_;
    submit(handle, std::string{manager_.path<CpuMesh>(handle)});
    return handle;
}

void AsyncMeshLoader::submit(MeshHandle handle, std::string path) {
    auto pending = std::make_shared<PendingLoad>();
    pending->handle = handle;
    pending->requestedAt = core::time::now();
    pending_.push_back(pending);

    scheduler_.submit([this, pending, path = std::move(path)] {
        pending->parseStartedAt = core::time::now();
        gltf::GltfLoadResult loaded = parse_ ? parse_(path) : gltf::loadGltfFile(config_.contentRoot, path);
        pending->parseFinishedAt = core::time::now();

        pending->readNs = loaded.readNs;
        pending->parseNs = loaded.parseNs;
        if (loaded.ok()) {
            pending->mesh = std::move(loaded.mesh);
        } else {
            pending->error = loaded.error;
            pending->detail = std::move(loaded.detail);
        }

        const event::Event completed =
            event::makeEvent(MeshLoadCompleted{.handle = pending->handle, .error = pending->error});

        while (!events_.publish(completed)) {
            std::this_thread::yield();
        }
    });
}

void AsyncMeshLoader::onCompleted(const MeshLoadCompleted& completed) noexcept {
    const auto found =
        std::find_if(pending_.begin(), pending_.end(), [&completed](const std::shared_ptr<PendingLoad>& load) {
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

    const core::time::Timestamp now = core::time::now();
    const std::uint64_t requestToCpuReadyNs = load->requestedAt ? (now - *load->requestedAt).ns() : 0;
    const std::uint64_t queueNs =
        (load->requestedAt && load->parseStartedAt) ? (*load->parseStartedAt - *load->requestedAt).ns() : 0;
    const std::uint64_t publishNs = load->parseFinishedAt ? (now - *load->parseFinishedAt).ns() : 0;

    if (completed.error != gltf::GltfError::None) {
        if (manager_.fail<CpuMesh>(completed.handle, completed.error)) {
            NXT_LOG_ERROR(Assets, Loaders,
                          "mesh load failed: handle={} path={} error={} category={} detail={} "
                          "request={:.3f}ms",
                          completed.handle.index(), manager_.path<CpuMesh>(completed.handle), gltf::toString(completed.error),
                          gltf::toString(gltf::categoryOf(completed.error)), load->detail, nsToMs(requestToCpuReadyNs));
            ++frameStats_.failed;
        } else {
            ++frameStats_.stale;
        }
        return;
    }

    if (manager_.complete<CpuMesh>(completed.handle, std::move(load->mesh))) {
        NXT_LOG_INFO(Assets, Loaders,
                     "mesh load timing: handle={} path={} queue={:.3f}ms read={:.3f}ms parse={:.3f}ms "
                     "publish={:.3f}ms requestToCpuReady={:.3f}ms",
                     completed.handle.index(), manager_.path<CpuMesh>(completed.handle), nsToMs(queueNs), nsToMs(load->readNs),
                     nsToMs(load->parseNs), nsToMs(publishNs), nsToMs(requestToCpuReadyNs));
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
