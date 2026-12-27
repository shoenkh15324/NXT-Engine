#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/diagnostics/profiler.hpp>
#include <nxt/core/time/timer.hpp>
#include <nxt/engine/engine.hpp>
#include <nxt/engine/scene/scene_proxy_bridge.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <string>

namespace nxt::engine {

BenchmarkResult Engine::runBenchmark(std::size_t warmupFrames, std::size_t frames,
                                     const std::function<void(std::size_t)>& onMeasuredFrame) {
    // warmup 값을 적용하고 이전 표본을 버린다. run()과 달리 중간 요약을 찍지 않아
    // 로그 I/O가 측정 구간에 섞이지 않는다.
    frameLoop_->resetStats(warmupFrames);

    const std::size_t totalFrames = warmupFrames + frames;
    core::time::Timestamp measureStart = core::time::now();
    std::size_t presented = 0;
    bool windowClosed = false;

    // 실행 중 최대 생존 자원이다. 워밍업까지 포함해 로딩 피크를 잡는다. 표본은
    // frame()이 끝난 뒤에 읽으므로 프레임 CPU 시간에 섞이지 않는다.
    std::uint64_t peakCpuBytes = 0;
    std::uint64_t peakGpuBytes = 0;
    std::size_t peakMeshes = 0;
    std::size_t peakTextures = 0;
    std::size_t peakReservedTextures = 0;
    std::size_t peakSceneObjects = 0;
    std::size_t peakWorldObjects = 0;

    while (presented < totalFrames) {
        const PumpResult result = pumpFrame();
        if (result == PumpResult::WindowClosed) {
            windowClosed = true;
            break;
        }
        if (result != PumpResult::Presented) {
            // 최소화 · out-of-date는 제시된 프레임이 아니다. 세지 않고 다음을 기다린다.
            continue;
        }

        ++presented;

        const ResourceSnapshot sample = resourceSnapshot();
        peakCpuBytes = std::max(peakCpuBytes, sample.meshCpuBytes + sample.textureCpuBytes);
        peakGpuBytes = std::max(peakGpuBytes, sample.gpuMeshBytes + sample.gpuTextureBytes);
        peakMeshes = std::max(peakMeshes, sample.gpuMeshes);
        peakTextures = std::max(peakTextures, sample.gpuTextures);
        peakReservedTextures = std::max(peakReservedTextures, sample.reservedGpuTextures);
        peakSceneObjects = std::max(peakSceneObjects, sample.sceneObjects);
        peakWorldObjects = std::max(peakWorldObjects, sample.worldObjects);

        if (presented == warmupFrames) {
            // 워밍업이 끝난 시점부터 벽시계 시간을 잰다. fps는 이 구간의 실제
            // 프레임률이므로 FIFO에서는 주사율 상한이 그대로 드러난다.
            measureStart = core::time::now();
        }

        if ((presented > warmupFrames) && onMeasuredFrame) {
            // 전환 주입 같은 앱 작업은 다음 프레임 전에 실행된다. 이 시간은
            // 방금 제시한 프레임의 표본에 들어가지 않는다.
            onMeasuredFrame(presented - warmupFrames - 1);
        }
    }
    const core::time::Timestamp measureEnd = core::time::now();

    // 마지막 레인 수만큼의 표본은 fence 신호를 기다려야 통계에 들어간다. 여기서
    // 비우지 않으면 리포트가 마지막 2~3프레임을 빠뜨린다.
    frameLoop_->flushStats();
    const FrameSummary summary = frameLoop_->stats().summary();

    const double wallSeconds = static_cast<double>((measureEnd - measureStart).ns()) / 1.0e9;
    const double fps = (wallSeconds > 0.0) ? static_cast<double>(summary.frames) / wallSeconds : 0.0;
    const double fpsUpper = (summary.cpuFrameMs > 0.0) ? (1000.0 / summary.cpuFrameMs) : 0.0;
    const double objectsPerSecond = fps * static_cast<double>(world_.objectCount());

    // 리포트 필드는 phase1-profiler-overhead.md §6을 따른다. 설정은 앱이 실행 전에
    // `benchmark: settings` 줄로 남기고, 여기서는 측정 결과만 남긴다.
    const renderer::Renderer::GraphStats graphStats = renderer_->lastGraphStats();
    const std::string shadowGpuText =
        (summary.shadowTimed && (graphStats.shadowResolution > 0))
            ? std::format("p50={:.3f} p95={:.3f}ms", summary.shadowGpuMs, summary.shadowGpuP95Ms)
            : std::string{"n/a"};
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: result status={} frames={} warmup={} wall={:.3f}s fps={:.1f} fps*={:.1f} "
                 "throughput={:.2f}M/s draws={} subDraws={} vertices={} instances={} batches={} instancesPerDraw={:.2} "
                 "profiler={} graphPasses={} barriers={} transientBytes={} materialBinds={} descriptorBinds={} "
                 "descriptorUpdates={} pipelines={} pipelineCreates={} shadowResolution={} shadowBytes={} "
                 "instanceUploadBytes={} instanceBuffers={} instanceBufferBytes={} instanceAllocations={} "
                 "bindlessAllocations={} bindlessReallocations={} bindlessMemoryBytes={} "
                 "indirectDraws={} indirectUploadBytes={} indirectBuffers={} indirectBufferBytes={} "
                 "indirectAllocations={}",
                 windowClosed ? "window-closed" : "ok", summary.frames, warmupFrames, wallSeconds, fps, fpsUpper,
                 objectsPerSecond / 1.0e6, graphStats.draws, graphStats.subDraws, graphStats.vertices,
                 graphStats.instances, graphStats.batches, graphStats.instancesPerDraw,
                 frameLoop_->profilerEnabled() ? "on" : "off", graphStats.passCount, graphStats.barrierCount,
                 graphStats.transientBytes, graphStats.materialBinds, graphStats.descriptorBinds,
                 graphStats.descriptorUpdates, graphStats.pipelineCount, graphStats.pipelineCreations,
                 graphStats.shadowResolution, graphStats.shadowMemoryBytes, graphStats.instanceUploadBytes,
                 graphStats.instanceBufferCount, graphStats.instanceBufferBytes, graphStats.instanceAllocationCount,
                 graphStats.bindlessAllocations, graphStats.bindlessReallocations, graphStats.bindlessMemoryBytes,
                 graphStats.indirectDraws, graphStats.indirectUploadBytes, graphStats.indirectBufferCount,
                 graphStats.indirectBufferBytes, graphStats.indirectAllocationCount);
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: cpu p50={:.3f} p95={:.3f}ms gpu{} p50={:.3f} p95={:.3f}ms shadowGpu {} fence p50={:.3f} "
                 "p95={:.3f}ms queueWait p50={:.3f} p95={:.3f}ms",
                 summary.cpuFrameMs, summary.cpuFrameP95Ms, summary.gpuApproximate ? "~" : "", summary.gpuFrameMs,
                 summary.gpuFrameP95Ms, shadowGpuText, summary.fenceWaitMs, summary.fenceWaitP95Ms, summary.queueWaitMs,
                 summary.queueWaitP95Ms);

    // 2-D2: 요청·업로드 총계와 실행 중 최대 생존 자원을 같은 리포트에 남긴다.
    const AssetLoader::AssetTotals& totals = assetLoader_->totals();
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: assets loadEvents={} completed={} failed={} stale={} meshCompleted={} "
                 "textureCompleted={} meshFailed={} textureFailed={} uploads={} meshUploads={} "
                 "textureUploads={} bytes={} deferred={} dropped={}",
                 totals.loadEvents, totals.loadCompleted, totals.loadFailed, totals.loadStale, totals.meshCompleted,
                 totals.textureCompleted, totals.meshFailed, totals.textureFailed, totals.uploads, totals.meshUploads,
                 totals.textureUploads, totals.uploadBytes, totals.uploadDeferred, totals.uploadDropped);

    BenchmarkResult benchmarkResult;
    benchmarkResult.windowClosed = windowClosed;
    benchmarkResult.warmupFrames = warmupFrames;
    benchmarkResult.summary = summary;
    benchmarkResult.graphStats = graphStats;
    benchmarkResult.assetTotals = totals;
    benchmarkResult.peakCpuBytes = peakCpuBytes;
    benchmarkResult.peakGpuBytes = peakGpuBytes;
    benchmarkResult.peakMeshes = peakMeshes;
    benchmarkResult.peakTextures = peakTextures;
    benchmarkResult.peakReservedTextures = peakReservedTextures;
    benchmarkResult.peakSceneObjects = peakSceneObjects;
    benchmarkResult.peakWorldObjects = peakWorldObjects;
    benchmarkResult.wallSeconds = wallSeconds;
    benchmarkResult.fps = fps;
    benchmarkResult.fpsUpper = fpsUpper;

    assetLoader_->clearTotals();
    NXT_LOG_INFO(Engine, FrameLoop,
                 "benchmark: memory peak cpu={}B gpu={}B bindless={}B meshes={} textures={} reservedTextures={} "
                 "sceneObjects={} worldObjects={}",
                 peakCpuBytes, peakGpuBytes, graphStats.bindlessMemoryBytes, peakMeshes, peakTextures,
                 peakReservedTextures, peakSceneObjects, peakWorldObjects);

    if (summary.segmentCount == 0) {
        return benchmarkResult;
    }

    std::string segments;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            segments += ' ';
        }
        segments += std::format("{} p50={:.3f} p95={:.3f}ms", summary.segments[index].name,
                                summary.segments[index].medianMs, summary.segments[index].p95Ms);
    }
    NXT_LOG_INFO(Engine, FrameLoop, "benchmark: segments {}", segments);
    return benchmarkResult;
}

ResourceSnapshot Engine::resourceSnapshot() const noexcept {
    const assets::AssetManagerStats cpu = assetLoader_->assetStats();
    const renderer::MeshRegistryStats meshes = renderer_->meshStats();
    const renderer::TextureRegistryStats textures = renderer_->textureStats();
    const renderer::Renderer::GraphStats graph = renderer_->lastGraphStats();

    return ResourceSnapshot{
        .liveMeshRequests = cpu.liveRequests,
        .cpuReadyMeshes = cpu.cpuReady,
        .meshCpuBytes = cpu.cpuBytes,
        .liveTextureRequests = cpu.liveTextureRequests,
        .cpuReadyTextures = cpu.cpuImages,
        .textureCpuBytes = cpu.cpuImageBytes,
        .gpuMeshes = meshes.count,
        .gpuMeshBytes = meshes.gpuBytes,
        .gpuTextures = textures.count,
        .reservedGpuTextures = textures.reserved,
        .gpuTextureBytes = textures.gpuBytes,
        .sceneObjects = scene_.objectCount(),
        .worldObjects = world_.objectCount(),
        .transientBytes = graph.transientBytes,
        .descriptorUpdates = graph.descriptorUpdates,
        .pipelineCount = graph.pipelineCount,
        .pipelineCreations = graph.pipelineCreations,
        .shadowResolution = graph.shadowResolution,
        .shadowMemoryBytes = graph.shadowMemoryBytes,
        .instanceBufferCount = graph.instanceBufferCount,
        .instanceBufferBytes = graph.instanceBufferBytes,
        .instanceAllocationCount = graph.instanceAllocationCount,
    };
}

void Engine::logFrameSummary() {
    const FrameSummary summary = frameLoop_->stats().summary();
    frameLoop_->stats().clear();

    if ((eventTotals_.published != 0) || (eventTotals_.dropped != 0)) {
        NXT_LOG_INFO(Engine, Event,
                     +"events: published={} processed={} dispatched={} unregistered={} invalid={} dropped={}",
                     eventTotals_.published, eventTotals_.processed, eventTotals_.dispatched, eventTotals_.unregistered,
                     eventTotals_.invalid, eventTotals_.dropped);
    }

    const auto& assetStats = assetLoader_->totals();
    if ((assetStats.loadEvents != 0) || (assetStats.uploads != 0) || (assetStats.uploadDropped != 0) ||
        (assetStats.uploadDeferred != 0)) {
        NXT_LOG_INFO(Assets, Loaders,
                     "assets: loadEvents={} completed={} meshCompleted={} textureCompleted={} failed={} "
                     "meshFailed={} textureFailed={} unreferenced={} stale={} uploads={} meshUploads={} "
                     "textureUploads={} bytes={} deferred={} dropped={}",
                     assetStats.loadEvents, assetStats.loadCompleted, assetStats.meshCompleted,
                     assetStats.textureCompleted, assetStats.loadFailed, assetStats.meshFailed,
                     assetStats.textureFailed, assetStats.textureUnreferenced, assetStats.loadStale, assetStats.uploads,
                     assetStats.meshUploads, assetStats.textureUploads, assetStats.uploadBytes,
                     assetStats.uploadDeferred, assetStats.uploadDropped);
    }
    assetLoader_->clearTotals();
    eventTotals_ = {};

    if (summary.frames == 0) {
        // 워밍업 중에는 버린 표본만 있어 요약할 것이 없다. 왜 로그가 없는지 알 수 있게
        // 남은 프레임 수를 알린다. clear()는 워밍업 카운터를 건드리지 않는다.
        if (frameLoop_->stats().isWarmingUp()) {
            NXT_LOG_INFO(Engine, FrameLoop, "warmup: {} frames left", frameLoop_->stats().warmupRemaining());
        }
        return;
    }

    // 평균 대신 중앙값과 p95를 남긴다. 평균은 한두 번 튀는 프레임에 끌려가서 "이 설정의
    // 비용"을 대표하지 못한다 (phase1.md §3).
    const renderer::Renderer::GraphStats graphStats = renderer_->lastGraphStats();
    NXT_LOG_INFO(Engine, FrameLoop,
                 "frame: n={} cpu p50={:.2f} p95={:.2f}ms gpu{} p50={:.2f} p95={:.2f}ms fence p50={:.2f} "
                 "p95={:.2f}ms queueWait p50={:.2f} p95={:.2f}ms draws={} subDraws={} vertices={} instances={} "
                 "batches={} instancesPerDraw={:.2} profiler={} graphPasses={} barriers={} transientBytes={} "
                 "materialBinds={} descriptorBinds={} descriptorUpdates={} pipelines={} pipelineCreates={} "
                 "instanceUploadBytes={} instanceBuffers={} instanceBufferBytes={} instanceAllocations={} "
                 "bindlessAllocations={} bindlessReallocations={} bindlessMemoryBytes={} indirectDraws={} "
                 "indirectUploadBytes={} indirectBuffers={} indirectBufferBytes={} indirectAllocations={}",
                 summary.frames, summary.cpuFrameMs, summary.cpuFrameP95Ms, summary.gpuApproximate ? "~" : "",
                 summary.gpuFrameMs, summary.gpuFrameP95Ms, summary.fenceWaitMs, summary.fenceWaitP95Ms,
                 summary.queueWaitMs, summary.queueWaitP95Ms, graphStats.draws, graphStats.subDraws,
                 graphStats.vertices, graphStats.instances, graphStats.batches, graphStats.instancesPerDraw,
                 frameLoop_->profilerEnabled() ? "on" : "off", graphStats.passCount, graphStats.barrierCount,
                 graphStats.transientBytes, graphStats.materialBinds, graphStats.descriptorBinds,
                 graphStats.descriptorUpdates, graphStats.pipelineCount, graphStats.pipelineCreations,
                 graphStats.instanceUploadBytes, graphStats.instanceBufferCount, graphStats.instanceBufferBytes,
                 graphStats.instanceAllocationCount, graphStats.bindlessAllocations, graphStats.bindlessReallocations,
                 graphStats.bindlessMemoryBytes, graphStats.indirectDraws, graphStats.indirectUploadBytes,
                 graphStats.indirectBufferCount, graphStats.indirectBufferBytes, graphStats.indirectAllocationCount);

    if (summary.segmentCount == 0) {
        return;
    }

    std::string segments;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            segments += ' ';
        }
        segments += std::format("{} p50={:.2f} p95={:.2f}ms", summary.segments[index].name,
                                summary.segments[index].medianMs, summary.segments[index].p95Ms);
    }
    NXT_LOG_INFO(Engine, FrameLoop, "cpu : {}", segments);
}

} // namespace nxt::engine
