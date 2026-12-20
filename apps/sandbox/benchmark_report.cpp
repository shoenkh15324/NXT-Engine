#include "benchmark_report.hpp"

#include <format>
#include <fstream>
#include <nxt/renderer/shadow/shadow_params.hpp>

namespace nxt::sandbox {

namespace {

#ifdef NXT_BUILD_TYPE
constexpr const char* kBuildType = NXT_BUILD_TYPE;
#else
constexpr const char* kBuildType = "unknown";
#endif

/// @brief JSON 문자열로 경로를 이스케이프한다.
[[nodiscard]]
std::string jsonEscape(const std::filesystem::path& path) {
    std::string escaped;
    for (const char ch : path.string()) {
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

} // namespace

bool benchmarkFailed(const engine::BenchmarkResult& result) noexcept {
    return result.windowClosed || hasAssetFailure(result);
}

bool writeBenchmarkReportJson(const std::filesystem::path& path, const Options& options,
                              const engine::BenchmarkResult& result, const BenchmarkReportInfo& info,
                              const renderer::Camera& camera) {
    const std::uint64_t fixtureHash = info.fixtureHash;
    const std::string& frameHash = info.frameHash;
    const std::size_t actualWorkers = info.actualWorkers;
    const std::size_t meshCount = info.meshCount;
    const std::size_t materialCount = info.materialCount;
    const engine::AssetLoader::AssetTotals& totals = result.assetTotals;
    const engine::FrameSummary& summary = result.summary;
    const bool assetFailed = hasAssetFailure(result);
    const char* status = "ok";
    if (result.windowClosed && assetFailed) {
        status = "window-closed/asset-failed";
    } else if (result.windowClosed) {
        status = "window-closed";
    } else if (assetFailed) {
        status = "asset-failed";
    }

    std::string segmentsJson;
    for (std::size_t index = 0; index < summary.segmentCount; ++index) {
        if (index != 0) {
            segmentsJson += ',';
        }
        segmentsJson += std::format("{{\"name\":\"{}\",\"p50\":{:.3f},\"p95\":{:.3f}}}",
                                    summary.segments[index].name ? summary.segments[index].name : "",
                                    summary.segments[index].medianMs, summary.segments[index].p95Ms);
    }

    const bool shadowMeasured = summary.shadowTimed && (result.graphStats.shadowResolution > 0);
    const std::string shadowGpuP50Json =
        shadowMeasured ? std::format("{:.3f}", summary.shadowGpuMs) : std::string{"null"};
    const std::string shadowGpuP95Json =
        shadowMeasured ? std::format("{:.3f}", summary.shadowGpuP95Ms) : std::string{"null"};

    const std::string text = std::format(
        "{{\"status\":\"{}\",\"version\":1,\"build\":\"{}\",\"features\":\"{}\",\"fixtureHash\":\"{:016x}\","
        "\"frameHash\":{},"
        "\"camera\":{{\"eye\":[{:.3f},{:.3f},{:.3f}],\"target\":[{:.3f},{:.3f},{:.3f}],\"up\":[{:.3f},{:.3f},{:.3f}],"
        "\"fovDeg\":{:.1f},\"near\":{:.3f},\"far\":{:.1f}}},"
        "\"settings\":{{\"content\":\"{}\",\"objects\":{},\"meshes\":{},\"materials\":{},\"requestedFrames\":{},"
        "\"warmup\":{},"
        "\"workers\":{},\"loadWorkers\":{},\"uploadBytesPerFrame\":{},\"present\":\"{}\",\"instancing\":\"{}\"}},"
        "\"shadow\":{{\"biasConstant\":{:.3f},\"biasSlope\":{:.3f},\"biasClamp\":{:.3f},\"normalOffset\":{:.3f},"
        "\"pcf\":\"{}\",\"enabled\":{},\"resolution\":{},\"memoryBytes\":{},\"gpuP50Ms\":{},\"gpuP95Ms\":{}}},"
        "\"result\":{{\"windowClosed\":{},\"frames\":{},\"wallSeconds\":{:.3f},\"fps\":{:.1f},\"fpsUpper\":{:.1f},"
        "\"draws\":{},\"batches\":{},\"instancesPerDraw\":{:.2},\"materialBinds\":{},\"descriptorUpdates\":{},"
        "\"pipelines\":{},\"pipelineCreates\":{}}},"
        "\"cpuMs\":{{\"p50\":{:.3f},\"p95\":{:.3f}}},"
        "\"gpuMs\":{{\"p50\":{:.3f},\"p95\":{:.3f},\"approximate\":{}}},"
        "\"fenceMs\":{{\"p50\":{:.3f},\"p95\":{:.3f}}},"
        "\"segments\":[{}],"
        "\"assets\":{{\"loadEvents\":{},\"loadCompleted\":{},\"loadFailed\":{},\"loadStale\":{},"
        "\"meshCompleted\":{},\"textureCompleted\":{},\"meshFailed\":{},\"textureFailed\":{},"
        "\"textureUnreferenced\":{},\"uploads\":{},\"meshUploads\":{},\"textureUploads\":{},\"bytes\":{},"
        "\"deferred\":{},\"dropped\":{}}},"
        "\"peak\":{{\"cpuBytes\":{},\"gpuBytes\":{},\"meshes\":{},\"textures\":{},\"reservedTextures\":{},"
        "\"sceneObjects\":{},\"worldObjects\":{}}}}}\n",
        status, kBuildType, engine::describeRenderFeatures(options.features), fixtureHash,
        frameHash.empty() ? "null" : std::format("\"{}\"", frameHash), camera.eye.x, camera.eye.y, camera.eye.z,
        camera.target.x, camera.target.y, camera.target.z, camera.up.x, camera.up.y, camera.up.z,
        camera.fovYRadians * (180.0f / renderer::kPiRadians), camera.nearPlane, camera.farPlane,
        jsonEscape(options.contentRoot), options.objectsSpecified ? options.objectCount : 0u, meshCount, materialCount,
        options.benchmarkFrames, result.warmupFrames, actualWorkers, options.loadWorkerCount,
        options.uploadBytesPerFrame, presentModeName(options.presentMode), options.features.instancing ? "on" : "off",
        nxt::renderer::kShadowDepthBiasConstantFactor, nxt::renderer::kShadowDepthBiasSlopeFactor,
        nxt::renderer::kShadowDepthBiasClamp, nxt::renderer::kShadowNormalOffsetScale,
        options.features.shadowPcf ? "on" : "off", (result.graphStats.shadowResolution > 0) ? "true" : "false",
        result.graphStats.shadowResolution, result.graphStats.shadowMemoryBytes, shadowGpuP50Json, shadowGpuP95Json,
        result.windowClosed ? "true" : "false", summary.frames, result.wallSeconds, result.fps, result.fpsUpper,
        summary.drawCalls, result.graphStats.batches, result.graphStats.instancesPerDraw,
        result.graphStats.materialBinds, result.graphStats.descriptorUpdates, result.graphStats.pipelineCount,
        result.graphStats.pipelineCreations, summary.cpuFrameMs, summary.cpuFrameP95Ms,
        summary.gpuFrameMs, summary.gpuFrameP95Ms, summary.gpuApproximate ? "true" : "false", summary.fenceWaitMs,
        summary.fenceWaitP95Ms, segmentsJson, totals.loadEvents, totals.loadCompleted, totals.loadFailed,
        totals.loadStale, totals.meshCompleted, totals.textureCompleted, totals.meshFailed, totals.textureFailed,
        totals.textureUnreferenced, totals.uploads, totals.meshUploads, totals.textureUploads, totals.uploadBytes,
        totals.uploadDeferred, totals.uploadDropped, result.peakCpuBytes, result.peakGpuBytes, result.peakMeshes,
        result.peakTextures, result.peakReservedTextures, result.peakSceneObjects, result.peakWorldObjects);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << text;
    return output.good();
}

} // namespace nxt::sandbox
