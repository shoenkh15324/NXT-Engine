#include "benchmark_report.hpp"

#include "feature_report.hpp"

#include <format>
#include <fstream>
#include <nxt/engine/device_features.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <string_view>

namespace nxt::sandbox {

namespace {

#ifdef NXT_BUILD_TYPE
constexpr const char* kBuildType = NXT_BUILD_TYPE;
#else
constexpr const char* kBuildType = "unknown";
#endif

/// @brief JSON 문자열로 값을 이스케이프한다.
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

/// @brief 자산 실패가 하나라도 있는지 반환한다.
[[nodiscard]]
bool hasAssetFailure(const engine::BenchmarkResult& result) noexcept {
    const engine::AssetLoader::AssetTotals& totals = result.assetTotals;
    return (totals.loadFailed != 0) || (totals.meshFailed != 0) || (totals.textureFailed != 0);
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
    return std::format(
        "\"eye\":[{:.3f},{:.3f},{:.3f}],\"target\":[{:.3f},{:.3f},{:.3f}],\"up\":[{:.3f},{:.3f},{:.3f}],"
        "\"fovDeg\":{:.1f},\"near\":{:.3f},\"far\":{:.1f}",
        camera.eye.x, camera.eye.y, camera.eye.z, camera.target.x, camera.target.y, camera.target.z, camera.up.x,
        camera.up.y, camera.up.z, camera.fovYRadians * (180.0f / renderer::kPiRadians), camera.nearPlane,
        camera.farPlane);
}

[[nodiscard]]
std::string settingsJson(const Options& options, const BenchmarkReportInfo& info, std::size_t warmupFrames) {
    const SceneKind sceneKind = resolveSceneKind(options);
    const std::uint32_t sceneObjects = options.objectsSpecified ? options.objectCount : 0u;
    const std::uint32_t sceneInstances = (sceneKind == SceneKind::Instances) ? options.instanceCount : 0u;

    return std::format(
        "\"scene\":\"{}\",\"content\":\"{}\",\"objects\":{},\"instances\":{},\"meshes\":{},\"materials\":{},"
        "\"requestedFrames\":{},\"warmup\":{},\"workers\":{},\"loadWorkers\":{},\"uploadBytesPerFrame\":{},"
        "\"present\":\"{}\",\"instancing\":\"{}\",\"multiDraw\":\"{}\",\"bindless\":\"{}\",\"indirect\":\"{}\","
        "\"asyncCompute\":\"{}\",\"transferQueue\":\"{}\"",
        sceneKindName(sceneKind), jsonEscape(options.contentRoot.string()), sceneObjects, sceneInstances,
        info.meshCount, info.materialCount, options.benchmarkFrames, warmupFrames, info.actualWorkers,
        options.loadWorkerCount, options.uploadBytesPerFrame, presentModeName(options.presentMode),
        options.features.instancing ? "on" : "off", options.features.multiDraw ? "on" : "off",
        options.features.bindless ? "on" : "off", options.features.indirect ? "on" : "off",
        options.features.asyncCompute ? "on" : "off", options.features.transferQueue ? "on" : "off");
}

[[nodiscard]]
std::string shadowJson(const Options& options, const engine::BenchmarkResult& result) {
    const engine::FrameSummary& summary = result.summary;
    const bool shadowMeasured = summary.shadowTimed && (result.graphStats.shadowResolution > 0);
    const std::string gpuP50 = shadowMeasured ? std::format("{:.3f}", summary.shadowGpuMs) : std::string{"null"};
    const std::string gpuP95 = shadowMeasured ? std::format("{:.3f}", summary.shadowGpuP95Ms) : std::string{"null"};

    return std::format(
        "\"biasConstant\":{:.3f},\"biasSlope\":{:.3f},\"biasClamp\":{:.3f},\"normalOffset\":{:.3f},"
        "\"pcf\":\"{}\",\"enabled\":{},\"resolution\":{},\"memoryBytes\":{},\"gpuP50Ms\":{},\"gpuP95Ms\":{}",
        renderer::kShadowDepthBiasConstantFactor, renderer::kShadowDepthBiasSlopeFactor,
        renderer::kShadowDepthBiasClamp, renderer::kShadowNormalOffsetScale, options.features.shadowPcf ? "on" : "off",
        (result.graphStats.shadowResolution > 0) ? "true" : "false", result.graphStats.shadowResolution,
        result.graphStats.shadowMemoryBytes, gpuP50, gpuP95);
}

[[nodiscard]]
std::string resultJson(const engine::BenchmarkResult& result) {
    const engine::FrameSummary& summary = result.summary;
    const renderer::Renderer::GraphStats& graph = result.graphStats;

    return std::format(
        "\"windowClosed\":{},\"frames\":{},\"wallSeconds\":{:.3f},\"fps\":{:.1f},\"fpsUpper\":{:.1f},"
        "\"draws\":{},\"subDraws\":{},\"vertices\":{},\"instances\":{},\"batches\":{},\"instancesPerDraw\":{:.2},"
        "\"materialBinds\":{},\"descriptorBinds\":{},\"descriptorUpdates\":{},\"pipelines\":{},"
        "\"pipelineCreates\":{},\"instanceUploadBytes\":{},\"instanceBuffers\":{},\"instanceBufferBytes\":{},"
        "\"instanceAllocations\":{},\"bindlessAllocations\":{},\"bindlessReallocations\":{},"
        "\"bindlessMemoryBytes\":{},\"indirectDraws\":{},\"indirectUploadBytes\":{},\"indirectBuffers\":{},"
        "\"indirectBufferBytes\":{},\"indirectAllocations\":{}",
        result.windowClosed ? "true" : "false", summary.frames, result.wallSeconds, result.fps, result.fpsUpper,
        graph.draws, graph.subDraws, graph.vertices, graph.instances, graph.batches, graph.instancesPerDraw,
        graph.materialBinds, graph.descriptorBinds, graph.descriptorUpdates, graph.pipelineCount,
        graph.pipelineCreations, graph.instanceUploadBytes, graph.instanceBufferCount, graph.instanceBufferBytes,
        graph.instanceAllocationCount, graph.bindlessAllocations, graph.bindlessReallocations,
        graph.bindlessMemoryBytes, graph.indirectDraws, graph.indirectUploadBytes, graph.indirectBufferCount,
        graph.indirectBufferBytes, graph.indirectAllocationCount);
}

[[nodiscard]]
std::string segmentsJson(const engine::FrameSummary& summary) {
    std::string json;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            json += ',';
        }
        const auto& segment = summary.segments[index];
        json += std::format("{{\"name\":\"{}\",\"p50\":{:.3f},\"p95\":{:.3f}}}",
                            jsonEscape(segment.name ? segment.name : ""), segment.medianMs, segment.p95Ms);
    }
    return json;
}

[[nodiscard]]
std::string assetsJson(const engine::AssetLoader::AssetTotals& totals) {
    return std::format(
        "\"loadEvents\":{},\"loadCompleted\":{},\"loadFailed\":{},\"loadStale\":{},\"meshCompleted\":{},"
        "\"textureCompleted\":{},\"meshFailed\":{},\"textureFailed\":{},\"textureUnreferenced\":{},\"uploads\":{},"
        "\"meshUploads\":{},\"textureUploads\":{},\"bytes\":{},\"deferred\":{},\"dropped\":{}",
        totals.loadEvents, totals.loadCompleted, totals.loadFailed, totals.loadStale, totals.meshCompleted,
        totals.textureCompleted, totals.meshFailed, totals.textureFailed, totals.textureUnreferenced, totals.uploads,
        totals.meshUploads, totals.textureUploads, totals.uploadBytes, totals.uploadDeferred, totals.uploadDropped);
}

[[nodiscard]]
std::string peakJson(const engine::BenchmarkResult& result) {
    return std::format(
        "\"cpuBytes\":{},\"gpuBytes\":{},\"meshes\":{},\"textures\":{},\"reservedTextures\":{},\"sceneObjects\":{},"
        "\"worldObjects\":{}",
        result.peakCpuBytes, result.peakGpuBytes, result.peakMeshes, result.peakTextures, result.peakReservedTextures,
        result.peakSceneObjects, result.peakWorldObjects);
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
    const std::string frameHash =
        info.frameHash.empty() ? std::string{"null"} : std::format("\"{}\"", jsonEscape(info.frameHash));

    const std::string text = std::format(
        "{{\"status\":\"{}\",\"version\":1,\"build\":\"{}\",\"features\":\"{}\",\"deviceFeatures\":\"{}\","
        "\"fixtureHash\":\"{:016x}\","
        "\"frameHash\":{},"
        "\"camera\":{{{}}},"
        "\"device\":{},"
        "\"settings\":{{{}}},"
        "\"shadow\":{{{}}},"
        "\"result\":{{{}}},"
        "\"cpuMs\":{{\"p50\":{:.3f},\"p95\":{:.3f}}},"
        "\"gpuMs\":{{\"p50\":{:.3f},\"p95\":{:.3f},\"approximate\":{}}},"
        "\"fenceMs\":{{\"p50\":{:.3f},\"p95\":{:.3f}}},"
        "\"queueMs\":{{\"p50\":{:.3f},\"p95\":{:.3f}}},"
        "\"segments\":[{}],"
        "\"assets\":{{{}}},"
        "\"peak\":{{{}}}}}\n",
        reportStatus(result, assetFailed), kBuildType, jsonEscape(engine::describeRenderFeatures(options.features)),
        jsonEscape(engine::describeDeviceFeatures(info.deviceFeatures)), info.fixtureHash, frameHash,
        cameraJson(camera), deviceFeaturesJsonObject(info.deviceFeatures),
        settingsJson(options, info, result.warmupFrames), shadowJson(options, result), resultJson(result),
        summary.cpuFrameMs, summary.cpuFrameP95Ms, summary.gpuFrameMs, summary.gpuFrameP95Ms,
        summary.gpuApproximate ? "true" : "false", summary.fenceWaitMs, summary.fenceWaitP95Ms,
        summary.queueWaitMs, summary.queueWaitP95Ms, segmentsJson(summary),
        assetsJson(result.assetTotals), peakJson(result));

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << text;
    return output.good();
}

} // namespace nxt::sandbox
