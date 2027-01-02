#include <format>
#include <nxt/engine/benchmark/benchmark_log.hpp>
#include <nxt/engine/engine.hpp>
#include <string_view>

namespace nxt::engine {

namespace {

/// @brief key=value 필드를 누적하는 작은 빌더이다.
class FieldWriter {
public:
    explicit FieldWriter(std::string_view prefix) {
        text_.append(prefix);
    }

    FieldWriter& text(std::string_view key, std::string_view value) {
        appendKey(key);
        text_.append(value);
        return *this;
    }

    FieldWriter& boolean(std::string_view key, bool value) {
        return text(key, value ? "on" : "off");
    }

    FieldWriter& integer(std::string_view key, std::uint64_t value) {
        appendKey(key);
        text_ += std::to_string(value);
        return *this;
    }

    FieldWriter& real(std::string_view key, double value, int precision, std::string_view suffix = {}) {
        appendKey(key);
        text_ += std::format("{:.{}f}{}", value, precision, suffix);
        return *this;
    }

    FieldWriter& raw(std::string_view key, std::string_view value) {
        return text(key, value);
    }

    /// @brief key 없이 공백으로 구분되는 토큰을 추가한다. 예: `cpu p50=...`.
    FieldWriter& token(std::string_view tokenText) {
        if (!first_) {
            text_.push_back(' ');
        }
        first_ = false;
        text_.append(tokenText);
        return *this;
    }

    [[nodiscard]]
    std::string finish() const {
        return text_;
    }

private:
    void appendKey(std::string_view key) {
        if (!first_) {
            text_.push_back(' ');
        }
        first_ = false;
        text_.append(key);
        text_.push_back('=');
    }

    std::string text_;
    bool first_{true};
};

[[nodiscard]]
constexpr double nsToMs(std::uint64_t nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / 1.0e6;
}

[[nodiscard]]
std::string timingText(double p50, double p95, int precision) {
    return std::format("p50={:.{}f} p95={:.{}f}ms", p50, precision, p95, precision);
}

void appendTiming(FieldWriter& writer, std::string_view key, double p50, double p95, int precision) {
    writer.token(std::format("{} {}", key, timingText(p50, p95, precision)));
}

void appendDrawCounts(FieldWriter& writer, const ::nxt::renderer::RendererGraphStats& graphStats) {
    writer.integer("draws", graphStats.draws)
        .integer("subDraws", graphStats.subDraws)
        .integer("vertices", graphStats.vertices)
        .integer("instances", graphStats.instances)
        .integer("batches", graphStats.batches)
        .real("instancesPerDraw", graphStats.instancesPerDraw, 2);
}

void appendFrameCounts(FieldWriter& writer, const ::nxt::renderer::RendererGraphStats& graphStats,
                       double objectsPerSecond) {
    writer.real("throughput", objectsPerSecond / 1.0e6, 2, "M/s");
    appendDrawCounts(writer, graphStats);
}

void appendShadowAndPassStats(FieldWriter& writer, const ::nxt::renderer::RendererGraphStats& graphStats,
                              bool profilerEnabled) {
    writer.boolean("profiler", profilerEnabled)
        .integer("graphPasses", graphStats.passCount)
        .integer("barriers", graphStats.barrierCount)
        .integer("transientBytes", graphStats.transientBytes)
        .integer("materialBinds", graphStats.materialBinds)
        .integer("descriptorBinds", graphStats.descriptorBinds)
        .integer("descriptorUpdates", graphStats.descriptorUpdates)
        .integer("pipelines", graphStats.pipelineCount)
        .integer("pipelineCreates", graphStats.pipelineCreations)
        .integer("shadowResolution", graphStats.shadowResolution)
        .integer("shadowBytes", graphStats.shadowMemoryBytes);
}

void appendInstanceAndBindlessStats(FieldWriter& writer, const ::nxt::renderer::RendererGraphStats& graphStats) {
    writer.integer("instanceUploadBytes", graphStats.instanceUploadBytes)
        .integer("instanceBuffers", graphStats.instanceBufferCount)
        .integer("instanceBufferBytes", graphStats.instanceBufferBytes)
        .integer("instanceAllocations", graphStats.instanceAllocationCount)
        .integer("bindlessAllocations", graphStats.bindlessAllocations)
        .integer("bindlessReallocations", graphStats.bindlessReallocations)
        .integer("bindlessMemoryBytes", graphStats.bindlessMemoryBytes);
}

void appendIndirectAndUploadStats(FieldWriter& writer, const ::nxt::renderer::RendererGraphStats& graphStats) {
    writer.integer("indirectDraws", graphStats.indirectDraws)
        .integer("indirectUploadBytes", graphStats.indirectUploadBytes)
        .integer("indirectBuffers", graphStats.indirectBufferCount)
        .integer("indirectBufferBytes", graphStats.indirectBufferBytes)
        .integer("indirectAllocations", graphStats.indirectAllocationCount)
        .boolean("uploadQueueActive", graphStats.uploadQueueActive)
        .integer("uploadQueueBytes", graphStats.uploadBytes)
        .integer("uploadQueueUploads", graphStats.uploadCount)
        .boolean("computeQueueActive", graphStats.computeQueueActive)
        .integer("computeDispatches", graphStats.computeDispatches);
}

void appendSummaryFrameStats(FieldWriter& writer, const ::nxt::renderer::RendererGraphStats& graphStats,
                             bool profilerEnabled) {
    appendShadowAndPassStats(writer, graphStats, profilerEnabled);
    appendInstanceAndBindlessStats(writer, graphStats);
    appendIndirectAndUploadStats(writer, graphStats);
}

} // namespace

std::string formatBenchmarkResultLine(const BenchmarkResult& result,
                                      const ::nxt::renderer::RendererGraphStats& graphStats, bool profilerEnabled,
                                      double objectsPerSecond) {
    FieldWriter writer("benchmark: result ");
    writer.text("status", result.windowClosed ? "window-closed" : "ok")
        .integer("frames", result.summary.frames)
        .integer("warmup", result.warmupFrames)
        .real("wall", result.wallSeconds, 3, "s")
        .real("fps", result.fps, 1)
        .real("fps*", result.fpsUpper, 1);
    appendFrameCounts(writer, graphStats, objectsPerSecond);
    appendSummaryFrameStats(writer, graphStats, profilerEnabled);
    return writer.finish();
}

std::string formatBenchmarkTimingLine(const FrameSummary& summary,
                                      const ::nxt::renderer::RendererGraphStats& graphStats) {
    FieldWriter writer("benchmark: ");
    appendTiming(writer, "cpu", summary.cpuFrameMs, summary.cpuFrameP95Ms, 3);
    writer.token(std::format("gpu{} p50={:.3f} p95={:.3f}ms", summary.gpuApproximate ? "~" : "", summary.gpuFrameMs,
                             summary.gpuFrameP95Ms));
    if (summary.shadowTimed && (graphStats.shadowResolution > 0)) {
        appendTiming(writer, "shadowGpu", summary.shadowGpuMs, summary.shadowGpuP95Ms, 3);
    } else {
        writer.token("shadowGpu n/a");
    }
    if (summary.iblTimed) {
        appendTiming(writer, "iblGpu", summary.iblGpuMs, summary.iblGpuP95Ms, 3);
    } else {
        writer.token("iblGpu n/a");
    }
    if (summary.postprocessTimed) {
        appendTiming(writer, "postprocessGpu", summary.postprocessGpuMs, summary.postprocessGpuP95Ms, 3);
    } else {
        writer.token("postprocessGpu n/a");
    }
    if (summary.volumetricTimed) {
        appendTiming(writer, "volumetricGpu", summary.volumetricGpuMs, summary.volumetricGpuP95Ms, 3);
    } else {
        writer.token("volumetricGpu n/a");
    }
    appendTiming(writer, "uploadCpu", summary.uploadCpuMs, summary.uploadCpuP95Ms, 3);
    if (summary.uploadTimed) {
        appendTiming(writer, "uploadGpu", summary.uploadGpuMs, summary.uploadGpuP95Ms, 3);
    } else {
        writer.token("uploadGpu n/a");
    }
    appendTiming(writer, "computeCpu", summary.computeCpuMs, summary.computeCpuP95Ms, 3);
    if (summary.computeTimed) {
        appendTiming(writer, "compute", summary.computeGpuMs, summary.computeGpuP95Ms, 3);
    } else {
        writer.token("compute n/a");
    }
    appendTiming(writer, "fence", summary.fenceWaitMs, summary.fenceWaitP95Ms, 3);
    appendTiming(writer, "queueWait", summary.queueWaitMs, summary.queueWaitP95Ms, 3);
    return writer.finish();
}

std::string formatBenchmarkAssetsLine(const BenchmarkResult& result) {
    const AssetLoader::AssetTotals& totals = result.assetTotals;
    FieldWriter writer("benchmark: assets ");
    writer.integer("loadEvents", totals.loadEvents)
        .integer("completed", totals.loadCompleted)
        .integer("failed", totals.loadFailed)
        .integer("stale", totals.loadStale)
        .integer("meshCompleted", totals.meshCompleted)
        .integer("textureCompleted", totals.textureCompleted)
        .integer("datasetCompleted", totals.datasetCompleted)
        .integer("meshFailed", totals.meshFailed)
        .integer("textureFailed", totals.textureFailed)
        .integer("datasetFailed", totals.datasetFailed)
        .integer("uploads", totals.uploads)
        .integer("meshUploads", totals.meshUploads)
        .integer("textureUploads", totals.textureUploads)
        .integer("datasetUploads", totals.datasetUploads)
        .integer("bytes", totals.uploadBytes)
        .integer("datasetUploadBytes", totals.datasetUploadBytes)
        .integer("deferred", totals.uploadDeferred)
        .integer("datasetDeferred", totals.datasetUploadDeferred)
        .integer("dropped", totals.uploadDropped);
    return writer.finish();
}

std::string formatBenchmarkDatasetLine(const BenchmarkResult& result) {
    const assets::dataset::DatasetStatus& status = result.dataset;
    FieldWriter writer("benchmark: dataset ");
    writer.text("state", assets::dataset::toString(status.state))
        .text("error", assets::dataset::toString(status.error.code))
        .text("stage", assets::dataset::toString(status.stage))
        .boolean("progressKnown", status.progressKnown)
        .real("progress", status.progress, 3)
        .integer("readBytes", status.readBytes)
        .integer("uploadBytes", status.uploadedBytes)
        .integer("totalBytes", status.totalBytes)
        .integer("totalUploadBytes", status.totalUploadBytes)
        .integer("id", status.id.value)
        .integer("generation", status.generation)
        .text("errorCategory", assets::dataset::toString(assets::dataset::categoryOf(status.error.code)))
        .text("messageKey", status.error.messageKey())
        .boolean("recoverable", status.error.recoverable());
    return writer.finish();
}

std::string formatBenchmarkDatasetTimingLine(const BenchmarkResult& result) {
    const AssetLoader::DatasetTiming& timing = result.datasetTiming;
    FieldWriter writer("benchmark: dataset timing ");
    writer.real("requestLatency", nsToMs(timing.requestLatencyNs), 3, "ms")
        .real("requestToCpuReady", nsToMs(timing.requestToCpuReadyNs), 3, "ms")
        .real("ready", nsToMs(timing.requestToReadyNs), 3, "ms")
        .real("upload", nsToMs(timing.uploadNs), 3, "ms")
        .real("uploadCpu", nsToMs(timing.uploadCpuNs), 3, "ms")
        .real("uploadGpu", nsToMs(timing.uploadGpuNs), 3, "ms")
        .integer("uploadFrames", timing.uploadFrames);
    return writer.finish();
}

std::string formatBenchmarkDataParametersLine(const BenchmarkResult& result) {
    FieldWriter writer("benchmark: data parameters ");
    for (const assets::dataset::DataParameterDescriptor& descriptor :
         assets::dataset::dataParameterDescriptors()) {
        writer.text(descriptor.key,
                    assets::dataset::formatDataParameterValue(result.dataParameters.value(descriptor.id)));
    }
    return writer.finish();
}

std::string formatBenchmarkTransferFunctionLine(const BenchmarkResult& result) {
    const renderer::TransferFunctionModel& model = result.transferFunction;
    const std::string key = result.transferFunctionKey.empty() ? std::string{"custom"} : result.transferFunctionKey;
    FieldWriter writer("benchmark: transfer function ");
    writer.text("key", key)
        .text("hash", std::format("{:016x}", result.transferFunctionHash))
        .integer("lutWidth", model.lutWidth)
        .text("colormap", renderer::colormapPresetName(model.colormap))
        .boolean("texelColor", model.texelColor)
        .boolean("uploadPending", result.transferFunctionUploadPending)
        .integer("uploadedBytes", result.transferFunctionUploadedBytes)
        .integer("totalUploadBytes", result.transferFunctionUploadTotalBytes);
    return writer.finish();
}

std::string formatBenchmarkMemoryLine(const BenchmarkResult& result,
                                      const ::nxt::renderer::RendererGraphStats& graphStats) {
    FieldWriter writer("benchmark: memory ");
    writer.integer("peakCpuBytes", result.peakCpuBytes)
        .integer("peakGpuBytes", result.peakGpuBytes)
        .integer("datasetCpuBytes", result.peakDatasetCpuBytes)
        .integer("bindlessBytes", graphStats.bindlessMemoryBytes)
        .integer("meshes", result.peakMeshes)
        .integer("textures", result.peakTextures)
        .integer("reservedTextures", result.peakReservedTextures)
        .integer("sceneObjects", result.peakSceneObjects)
        .integer("worldObjects", result.peakWorldObjects)
        .integer("iblBytes", graphStats.iblMemoryBytes)
        .integer("postprocessBytes", graphStats.postprocessMemoryBytes)
        .integer("particleBytes", graphStats.particleMemoryBytes)
        .integer("volumeBytes", graphStats.volumeMemoryBytes);
    return writer.finish();
}

std::string formatSegmentsLine(const FrameSummary& summary, int precision) {
    std::string line;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (!line.empty()) {
            line.push_back(' ');
        }
        const auto& segment = summary.segments[index];
        line += std::format("{} p50={:.{}f} p95={:.{}f}ms", segment.name, segment.medianMs, precision, segment.p95Ms,
                            precision);
    }
    return line;
}

std::string formatFrameSummaryLine(const FrameSummary& summary, const ::nxt::renderer::RendererGraphStats& graphStats,
                                   bool profilerEnabled) {
    FieldWriter writer("frame: ");
    writer.integer("n", summary.frames);
    appendTiming(writer, "cpu", summary.cpuFrameMs, summary.cpuFrameP95Ms, 2);
    writer.token(std::format("gpu{} p50={:.2f} p95={:.2f}ms", summary.gpuApproximate ? "~" : "", summary.gpuFrameMs,
                             summary.gpuFrameP95Ms));
    appendTiming(writer, "fence", summary.fenceWaitMs, summary.fenceWaitP95Ms, 2);
    appendTiming(writer, "queueWait", summary.queueWaitMs, summary.queueWaitP95Ms, 2);
    appendTiming(writer, "uploadCpu", summary.uploadCpuMs, summary.uploadCpuP95Ms, 2);
    appendTiming(writer, "uploadGpu", summary.uploadGpuMs, summary.uploadGpuP95Ms, 2);
    appendTiming(writer, "computeCpu", summary.computeCpuMs, summary.computeCpuP95Ms, 2);
    if (summary.computeTimed) {
        appendTiming(writer, "compute", summary.computeGpuMs, summary.computeGpuP95Ms, 2);
    } else {
        writer.token("compute n/a");
    }
    writer.boolean("uploadQueue", graphStats.uploadQueueActive)
        .integer("uploadBytes", graphStats.uploadBytes)
        .integer("uploadCount", graphStats.uploadCount)
        .boolean("computeQueue", graphStats.computeQueueActive)
        .integer("computeDispatches", graphStats.computeDispatches);
    appendDrawCounts(writer, graphStats);
    appendSummaryFrameStats(writer, graphStats, profilerEnabled);
    return writer.finish();
}

} // namespace nxt::engine
