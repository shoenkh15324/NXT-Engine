#include "benchmark_report.hpp"

#include "feature_report.hpp"

#include <format>
#include <fstream>
#include <nxt/engine/features/device_features.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <string>
#include <string_view>
#include <utility>

namespace nxt::sandbox {

namespace {

#ifdef NXT_BUILD_TYPE
constexpr const char* kBuildType = NXT_BUILD_TYPE;
#else
constexpr const char* kBuildType = "unknown";
#endif

/// @brief JSON 문자열 값을 이스케이프한다.
[[nodiscard]]
std::string jsonEscape(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (const char ch : text) {
        if ((ch == '\\') || (ch == '"')) {
            escaped += '\\';
        }
        escaped += ch;
    }
    return escaped;
}

/**
 * @brief key=value JSON 객체 문자열을 만들기 위한 작은 빌더이다.
 *
 * 필문 하나를 한 문장으로 추가해 긴 std::format 한 줄을 피한다.
 */
class JsonObject {
public:
    JsonObject& stringField(std::string_view key, std::string_view value) {
        appendKey(key);
        text_.push_back('"');
        text_ += jsonEscape(value);
        text_.push_back('"');
        return *this;
    }

    JsonObject& boolField(std::string_view key, bool value) {
        appendKey(key);
        text_ += value ? "true" : "false";
        return *this;
    }

    template <typename... Args>
    JsonObject& number(std::string_view key, std::format_string<Args...> fmt, Args&&... args) {
        appendKey(key);
        text_ += std::format(fmt, std::forward<Args>(args)...);
        return *this;
    }

    JsonObject& rawField(std::string_view key, std::string_view rawJson) {
        appendKey(key);
        text_ += rawJson;
        return *this;
    }

    [[nodiscard]]
    std::string finish() const {
        return text_ + '}';
    }

private:
    void appendKey(std::string_view key) {
        if (!first_) {
            text_.push_back(',');
        }
        first_ = false;
        text_.push_back('"');
        text_.append(key);
        text_.append("\":");
    }

    std::string text_{"{"};
    bool first_{true};
};

[[nodiscard]]
std::string timingJson(double p50, double p95) {
    JsonObject object;
    object.number("p50", "{:.3f}", p50);
    object.number("p95", "{:.3f}", p95);
    return object.finish();
}

[[nodiscard]]
std::string gpuTimingJson(const engine::FrameSummary& summary) {
    JsonObject object;
    object.number("p50", "{:.3f}", summary.gpuFrameMs);
    object.number("p95", "{:.3f}", summary.gpuFrameP95Ms);
    object.boolField("approximate", summary.gpuApproximate);
    return object.finish();
}

[[nodiscard]]
std::string uploadGpuTimingJson(const engine::FrameSummary& summary) {
    JsonObject object;
    object.number("p50", "{:.3f}", summary.uploadGpuMs);
    object.number("p95", "{:.3f}", summary.uploadGpuP95Ms);
    object.boolField("timed", summary.uploadTimed);
    return object.finish();
}

[[nodiscard]]
std::string computeGpuTimingJson(const engine::FrameSummary& summary) {
    JsonObject object;
    object.number("p50", "{:.3f}", summary.computeGpuMs);
    object.number("p95", "{:.3f}", summary.computeGpuP95Ms);
    object.boolField("timed", summary.computeTimed);
    return object.finish();
}

[[nodiscard]]
std::string stageGpuTimingJson(double p50, double p95, bool timed) {
    JsonObject object;
    object.number("p50", "{:.3f}", p50);
    object.number("p95", "{:.3f}", p95);
    object.boolField("timed", timed);
    return object.finish();
}

/// @brief 자산 실패가 하나라도 있는지 반환한다.
[[nodiscard]]
bool hasAssetFailure(const engine::BenchmarkResult& result) noexcept {
    const engine::AssetLoader::AssetTotals& totals = result.assetTotals;
    return (totals.loadFailed != 0) || (totals.meshFailed != 0) || (totals.textureFailed != 0) ||
           (totals.datasetFailed != 0);
}

/// @brief 결과 상태 문자열을 정한다.
[[nodiscard]]
const char* reportStatus(const engine::BenchmarkResult& result, bool assetFailed) noexcept {
    if (result.windowClosed && assetFailed) {
        return "window-closed/asset-failed";
    }
    if (result.windowClosed) {
        return "window-closed";
    }
    if (assetFailed) {
        return "asset-failed";
    }
    return "ok";
}

[[nodiscard]]
std::string cameraJson(const renderer::Camera& camera) {
    JsonObject object;
    object.number("eye", "[{:.3f},{:.3f},{:.3f}]", camera.eye.x, camera.eye.y, camera.eye.z);
    object.number("target", "[{:.3f},{:.3f},{:.3f}]", camera.target.x, camera.target.y, camera.target.z);
    object.number("up", "[{:.3f},{:.3f},{:.3f}]", camera.up.x, camera.up.y, camera.up.z);
    object.number("fovDeg", "{:.1f}", camera.fovYRadians * (180.0f / renderer::kPiRadians));
    object.number("near", "{:.3f}", camera.nearPlane);
    object.number("far", "{:.1f}", camera.farPlane);
    return object.finish();
}

[[nodiscard]]
std::string settingsJson(const Options& options, const BenchmarkReportInfo& info, std::size_t warmupFrames) {
    const SceneKind sceneKind = resolveSceneKind(options);
    JsonObject object;
    object.stringField("scene", sceneKindName(sceneKind));
    object.stringField("content", options.contentRoot.string());
    object.stringField("data", options.features.data ? "on" : "off");
    object.stringField("dataPath", options.dataPath.string());
    object.number("objects", "{}", options.objectsSpecified ? options.objectCount : 0u);
    object.number("instances", "{}", (sceneKind == SceneKind::Instances) ? options.instanceCount : 0u);
    object.number("meshes", "{}", info.meshCount);
    object.number("materials", "{}", info.materialCount);
    object.number("requestedFrames", "{}", options.benchmarkFrames);
    object.number("warmup", "{}", warmupFrames);
    object.number("workers", "{}", info.actualWorkers);
    object.number("loadWorkers", "{}", options.loadWorkerCount);
    object.number("uploadBytesPerFrame", "{}", options.uploadBytesPerFrame);
    object.number("tfUploadBytesPerFrame", "{}", options.tfUploadBytesPerFrame);
    object.stringField("present", presentModeName(options.presentMode));
    object.stringField("skybox", renderer::skyboxModeName(options.features.skybox));
    object.stringField("ibl", options.features.ibl ? "on" : "off");
    object.number("iblIrradianceSize", "{}", options.features.iblIrradianceSize);
    object.number("iblPrefilterSize", "{}", options.features.iblPrefilterSize);
    object.number("iblPrefilterMipLevels", "{}", options.features.iblPrefilterMipLevels);
    object.number("iblBrdfLutSize", "{}", options.features.iblBrdfLutSize);
    object.stringField("postprocess", options.features.postprocess ? "on" : "off");
    object.number("exposure", "{:.3f}", options.features.exposure);
    object.stringField("instancing", options.features.instancing ? "on" : "off");
    object.stringField("multiDraw", options.features.multiDraw ? "on" : "off");
    object.stringField("bindless", options.features.bindless ? "on" : "off");
    object.stringField("indirect", options.features.indirect ? "on" : "off");
    object.stringField("gpuCull", options.features.gpuCull ? "on" : "off");
    object.stringField("multiIndirect", options.features.multiIndirect ? "on" : "off");
    object.stringField("indirectVerify", options.features.indirectVerify ? "on" : "off");
    object.stringField("asyncCompute", options.features.asyncCompute ? "on" : "off");
    object.stringField("transferQueue", options.features.transferQueue ? "on" : "off");
    object.stringField("compute", options.features.compute ? "on" : "off");
    object.number("particles", "{}", options.features.particleCount);
    object.stringField("volumetric", options.features.volumetric ? "on" : "off");
    object.number("rayMarchSteps", "{}", options.features.rayMarchSteps);
    object.number("volumeSize", "{}", options.features.volumeSize);
    object.stringField("transfer", renderer::volumeTransferPresetName(options.features.transferPreset));
    return object.finish();
}

[[nodiscard]]
std::string transferFunctionJson(const engine::BenchmarkResult& result) {
    const renderer::TransferFunctionModel& model = result.transferFunction;
    const std::string key = result.transferFunctionKey.empty() ? std::string{"custom"} : result.transferFunctionKey;
    JsonObject object;
    object.stringField("key", key);
    object.stringField("hash", std::format("{:016x}", result.transferFunctionHash));
    object.number("lutWidth", "{}", model.lutWidth);
    object.number("gpuLutWidth", "{}", renderer::kVolumeTransferLutWidth);
    object.stringField("colormap", renderer::colormapPresetName(model.colormap));
    object.boolField("texelColor", model.texelColor);
    object.boolField("uploadPending", result.transferFunctionUploadPending);
    object.number("uploadedBytes", "{}", result.transferFunctionUploadedBytes);
    object.number("totalUploadBytes", "{}", result.transferFunctionUploadTotalBytes);
    return object.finish();
}

[[nodiscard]]
std::string shadowJson(const Options& options, const engine::BenchmarkResult& result) {
    const engine::FrameSummary& summary = result.summary;
    const bool shadowMeasured = summary.shadowTimed && (result.graphStats.shadowResolution > 0);
    JsonObject object;
    object.number("biasConstant", "{:.3f}", renderer::kShadowDepthBiasConstantFactor);
    object.number("biasSlope", "{:.3f}", renderer::kShadowDepthBiasSlopeFactor);
    object.number("biasClamp", "{:.3f}", renderer::kShadowDepthBiasClamp);
    object.number("normalOffset", "{:.3f}", renderer::kShadowNormalOffsetScale);
    object.stringField("pcf", options.features.shadowPcf ? "on" : "off");
    object.boolField("enabled", result.graphStats.shadowResolution > 0);
    object.number("resolution", "{}", result.graphStats.shadowResolution);
    object.number("memoryBytes", "{}", result.graphStats.shadowMemoryBytes);
    if (shadowMeasured) {
        object.number("gpuP50Ms", "{:.3f}", summary.shadowGpuMs);
        object.number("gpuP95Ms", "{:.3f}", summary.shadowGpuP95Ms);
    } else {
        object.rawField("gpuP50Ms", "null");
        object.rawField("gpuP95Ms", "null");
    }
    return object.finish();
}

[[nodiscard]]
std::string resultJson(const engine::BenchmarkResult& result) {
    const engine::FrameSummary& summary = result.summary;
    const renderer::Renderer::GraphStats& graph = result.graphStats;
    JsonObject object;
    object.boolField("windowClosed", result.windowClosed);
    object.number("frames", "{}", summary.frames);
    object.number("wallSeconds", "{:.3f}", result.wallSeconds);
    object.number("fps", "{:.1f}", result.fps);
    object.number("fpsUpper", "{:.1f}", result.fpsUpper);
    object.number("draws", "{}", graph.draws);
    object.number("subDraws", "{}", graph.subDraws);
    object.number("vertices", "{}", graph.vertices);
    object.number("instances", "{}", graph.instances);
    object.number("batches", "{}", graph.batches);
    object.number("instancesPerDraw", "{:.2f}", graph.instancesPerDraw);
    object.number("materialBinds", "{}", graph.materialBinds);
    object.number("descriptorBinds", "{}", graph.descriptorBinds);
    object.number("descriptorUpdates", "{}", graph.descriptorUpdates);
    object.number("pipelines", "{}", graph.pipelineCount);
    object.number("pipelineCreates", "{}", graph.pipelineCreations);
    object.number("instanceUploadBytes", "{}", graph.instanceUploadBytes);
    object.number("instanceBuffers", "{}", graph.instanceBufferCount);
    object.number("instanceBufferBytes", "{}", graph.instanceBufferBytes);
    object.number("instanceAllocations", "{}", graph.instanceAllocationCount);
    object.number("bindlessAllocations", "{}", graph.bindlessAllocations);
    object.number("bindlessReallocations", "{}", graph.bindlessReallocations);
    object.number("bindlessMemoryBytes", "{}", graph.bindlessMemoryBytes);
    object.number("indirectDraws", "{}", graph.indirectDraws);
    object.number("indirectUploadBytes", "{}", graph.indirectUploadBytes);
    object.number("indirectBuffers", "{}", graph.indirectBufferCount);
    object.number("indirectBufferBytes", "{}", graph.indirectBufferBytes);
    object.number("indirectAllocations", "{}", graph.indirectAllocationCount);
    object.boolField("uploadQueueActive", graph.uploadQueueActive);
    object.number("uploadBytes", "{}", graph.uploadBytes);
    object.number("uploadCount", "{}", graph.uploadCount);
    object.boolField("computeQueueActive", graph.computeQueueActive);
    object.number("computeDispatches", "{}", graph.computeDispatches);
    object.number("iblMemoryBytes", "{}", graph.iblMemoryBytes);
    object.number("postprocessMemoryBytes", "{}", graph.postprocessMemoryBytes);
    object.number("particleMemoryBytes", "{}", graph.particleMemoryBytes);
    object.number("volumeMemoryBytes", "{}", graph.volumeMemoryBytes);
    return object.finish();
}

[[nodiscard]]
std::string segmentsArrayJson(const engine::FrameSummary& summary) {
    std::string json{"["};
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            json += ',';
        }
        const auto& segment = summary.segments[index];
        JsonObject item;
        item.stringField("name", segment.name ? segment.name : "");
        item.number("p50", "{:.3f}", segment.medianMs);
        item.number("p95", "{:.3f}", segment.p95Ms);
        json += item.finish();
    }
    json += ']';
    return json;
}

[[nodiscard]]
std::string assetsJson(const engine::AssetLoader::AssetTotals& totals) {
    JsonObject object;
    object.number("loadEvents", "{}", totals.loadEvents);
    object.number("loadCompleted", "{}", totals.loadCompleted);
    object.number("loadFailed", "{}", totals.loadFailed);
    object.number("loadStale", "{}", totals.loadStale);
    object.number("meshCompleted", "{}", totals.meshCompleted);
    object.number("textureCompleted", "{}", totals.textureCompleted);
    object.number("datasetCompleted", "{}", totals.datasetCompleted);
    object.number("meshFailed", "{}", totals.meshFailed);
    object.number("textureFailed", "{}", totals.textureFailed);
    object.number("datasetFailed", "{}", totals.datasetFailed);
    object.number("textureUnreferenced", "{}", totals.textureUnreferenced);
    object.number("uploads", "{}", totals.uploads);
    object.number("meshUploads", "{}", totals.meshUploads);
    object.number("textureUploads", "{}", totals.textureUploads);
    object.number("datasetUploads", "{}", totals.datasetUploads);
    object.number("bytes", "{}", totals.uploadBytes);
    object.number("datasetUploadBytes", "{}", totals.datasetUploadBytes);
    object.number("deferred", "{}", totals.uploadDeferred);
    object.number("datasetDeferred", "{}", totals.datasetUploadDeferred);
    object.number("dropped", "{}", totals.uploadDropped);
    return object.finish();
}

[[nodiscard]]
constexpr double nsToMs(std::uint64_t nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) / 1.0e6;
}

[[nodiscard]]
std::string datasetJson(const engine::BenchmarkResult& result) {
    const ::nxt::assets::dataset::DatasetStatus& status = result.dataset;
    JsonObject object;
    object.number("id", "{}", status.id.value);
    object.number("generation", "{}", status.generation);
    object.stringField("state", ::nxt::assets::dataset::toString(status.state));
    object.stringField("error", ::nxt::assets::dataset::toString(status.error.code));
    object.stringField("errorCategory",
                       ::nxt::assets::dataset::toString(::nxt::assets::dataset::categoryOf(status.error.code)));
    object.stringField("stage", ::nxt::assets::dataset::toString(status.stage));
    object.stringField("messageKey", status.error.messageKey());
    object.boolField("recoverable", status.error.recoverable());
    object.stringField("sourcePath", status.sourcePath);
    object.boolField("progressKnown", status.progressKnown);
    object.number("progress", "{:.3f}", status.progress);
    object.number("readBytes", "{}", status.readBytes);
    object.number("uploadedBytes", "{}", status.uploadedBytes);
    object.number("totalBytes", "{}", status.totalBytes);
    object.number("totalUploadBytes", "{}", status.totalUploadBytes);
    if (status.metadata.has_value()) {
        const ::nxt::assets::dataset::DatasetMetadata& metadata = *status.metadata;
        object.stringField("path", metadata.sourcePath.string());
        object.stringField("format", ::nxt::assets::dataset::toString(metadata.format));
        object.stringField("scalarType", ::nxt::assets::dataset::toString(metadata.scalarType));
        object.number("dimX", "{}", metadata.dims[0]);
        object.number("dimY", "{}", metadata.dims[1]);
        object.number("dimZ", "{}", metadata.dims[2]);
        object.number("channels", "{}", metadata.channels);
        object.number("valueMin", "{:.6g}", metadata.valueMin);
        object.number("valueMax", "{:.6g}", metadata.valueMax);
        object.number("spacingX", "{:.6g}", metadata.voxelSpacing[0]);
        object.number("spacingY", "{:.6g}", metadata.voxelSpacing[1]);
        object.number("spacingZ", "{:.6g}", metadata.voxelSpacing[2]);
        object.stringField("unit", metadata.unit);
        object.stringField("axes", ::nxt::assets::dataset::toString(metadata.axisOrder));
        object.stringField("coordinateSystem",
                           ::nxt::assets::dataset::toString(metadata.coordinateSystem));
        object.stringField("transfer", metadata.recommendedTransfer);
        object.number("formatVersion", "{}", metadata.formatVersion);
        object.number("fileBytes", "{}", metadata.fileBytes);
        object.stringField("hash", std::format("{:016x}", metadata.contentHash));
        object.number("voxelCount", "{}", metadata.voxelCount());
    }
    const engine::AssetLoader::DatasetTiming& timing = result.datasetTiming;
    object.number("requestLatencyMs", "{:.3f}", nsToMs(timing.requestLatencyNs));
    object.number("requestToCpuReadyMs", "{:.3f}", nsToMs(timing.requestToCpuReadyNs));
    object.number("readyMs", "{:.3f}", nsToMs(timing.requestToReadyNs));
    object.number("uploadMs", "{:.3f}", nsToMs(timing.uploadNs));
    object.number("uploadCpuMs", "{:.3f}", nsToMs(timing.uploadCpuNs));
    object.number("uploadGpuMs", "{:.3f}", nsToMs(timing.uploadGpuNs));
    object.number("uploadFrames", "{}", timing.uploadFrames);
    return object.finish();
}

[[nodiscard]]
std::string dataParameterValueJson(const ::nxt::assets::dataset::DataParameterValue& value) {
    if (const auto* boolean = std::get_if<bool>(&value)) {
        return *boolean ? "true" : "false";
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*integer);
    }
    if (const auto* number = std::get_if<double>(&value)) {
        return std::format("{:.9g}", *number);
    }
    if (const auto* vector = std::get_if<::nxt::assets::dataset::DataParameterVec3>(&value)) {
        return std::format("[{:.9g},{:.9g},{:.9g}]", (*vector)[0], (*vector)[1], (*vector)[2]);
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return "\"" + jsonEscape(*text) + "\"";
    }
    return "null";
}

[[nodiscard]]
std::string dataParametersJson(const engine::BenchmarkResult& result) {
    JsonObject object;
    for (const ::nxt::assets::dataset::DataParameterDescriptor& descriptor :
         ::nxt::assets::dataset::dataParameterDescriptors()) {
        object.rawField(descriptor.key, dataParameterValueJson(result.dataParameters.value(descriptor.id)));
    }
    return object.finish();
}

[[nodiscard]]
std::string peakJson(const engine::BenchmarkResult& result) {
    JsonObject object;
    object.number("cpuBytes", "{}", result.peakCpuBytes);
    object.number("gpuBytes", "{}", result.peakGpuBytes);
    object.number("datasetCpuBytes", "{}", result.peakDatasetCpuBytes);
    object.number("volumeMemoryBytes", "{}", result.peakVolumeMemoryBytes);
    object.number("meshes", "{}", result.peakMeshes);
    object.number("textures", "{}", result.peakTextures);
    object.number("reservedTextures", "{}", result.peakReservedTextures);
    object.number("sceneObjects", "{}", result.peakSceneObjects);
    object.number("worldObjects", "{}", result.peakWorldObjects);
    return object.finish();
}

} // namespace

bool benchmarkFailed(const engine::BenchmarkResult& result) noexcept {
    return result.windowClosed || hasAssetFailure(result);
}

bool writeBenchmarkReportJson(const std::filesystem::path& path, const Options& options,
                              const engine::BenchmarkResult& result, const BenchmarkReportInfo& info,
                              const renderer::Camera& camera) {
    const bool assetFailed = hasAssetFailure(result);
    const engine::FrameSummary& summary = result.summary;

    JsonObject root;
    root.stringField("status", reportStatus(result, assetFailed));
    root.number("version", "{}", 1);
    root.stringField("build", kBuildType);
    root.stringField("features", engine::describeRenderFeatures(options.features));
    root.stringField("deviceFeatures", engine::describeDeviceFeatures(info.deviceFeatures));
    root.stringField("fixtureHash", std::format("{:016x}", info.fixtureHash));
    if (info.frameHash.empty()) {
        root.rawField("frameHash", "null");
    } else {
        root.stringField("frameHash", info.frameHash);
    }
    root.rawField("camera", cameraJson(camera));
    root.rawField("device", deviceFeaturesJsonObject(info.deviceFeatures));
    root.rawField("settings", settingsJson(options, info, result.warmupFrames));
    root.rawField("shadow", shadowJson(options, result));
    root.rawField("result", resultJson(result));
    root.rawField("cpuMs", timingJson(summary.cpuFrameMs, summary.cpuFrameP95Ms));
    root.rawField("gpuMs", gpuTimingJson(summary));
    root.rawField("fenceMs", timingJson(summary.fenceWaitMs, summary.fenceWaitP95Ms));
    root.rawField("queueMs", timingJson(summary.queueWaitMs, summary.queueWaitP95Ms));
    root.rawField("uploadCpuMs", timingJson(summary.uploadCpuMs, summary.uploadCpuP95Ms));
    root.rawField("uploadGpuMs", uploadGpuTimingJson(summary));
    root.rawField("computeCpuMs", timingJson(summary.computeCpuMs, summary.computeCpuP95Ms));
    root.rawField("computeMs", computeGpuTimingJson(summary));
    root.rawField("iblGpuMs",
                  stageGpuTimingJson(summary.iblGpuMs, summary.iblGpuP95Ms, summary.iblTimed));
    root.rawField("postprocessGpuMs", stageGpuTimingJson(summary.postprocessGpuMs, summary.postprocessGpuP95Ms,
                                                        summary.postprocessTimed));
    root.rawField("volumetricGpuMs", stageGpuTimingJson(summary.volumetricGpuMs, summary.volumetricGpuP95Ms,
                                                        summary.volumetricTimed));
    root.rawField("segments", segmentsArrayJson(summary));
    root.rawField("assets", assetsJson(result.assetTotals));
    root.rawField("dataset", datasetJson(result));
    root.rawField("dataParameters", dataParametersJson(result));
    root.rawField("transferFunction", transferFunctionJson(result));
    root.rawField("peak", peakJson(result));

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << root.finish() << '\n';
    return output.good();
}

} // namespace nxt::sandbox
