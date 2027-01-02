#include <doctest/doctest.h>
#include <format>
#include <nxt/engine/benchmark/benchmark_log.hpp>
#include <nxt/engine/engine.hpp>

TEST_CASE("benchmark log formatter preserves timing tokens (5-C2)") {
    nxt::engine::FrameSummary summary;
    summary.frames = 3;
    summary.cpuFrameMs = 1.25;
    summary.cpuFrameP95Ms = 2.5;
    summary.gpuFrameMs = 0.5;
    summary.gpuFrameP95Ms = 0.75;
    summary.fenceWaitMs = 0.25;
    summary.fenceWaitP95Ms = 0.5;
    summary.queueWaitMs = 0.0625;
    summary.queueWaitP95Ms = 0.125;
    summary.uploadCpuMs = 0.25;
    summary.uploadCpuP95Ms = 0.5;
    summary.uploadGpuMs = 0.1;
    summary.uploadGpuP95Ms = 0.2;
    summary.uploadTimed = true;
    summary.uploadCount = 2;
    summary.uploadBytes = 4096;
    summary.computeCpuMs = 0.3;
    summary.computeCpuP95Ms = 0.4;
    summary.computeGpuMs = 0.05;
    summary.computeGpuP95Ms = 0.1;
    summary.computeTimed = true;
    summary.computeDispatches = 1;
    summary.volumetricGpuMs = 0.02;
    summary.volumetricGpuP95Ms = 0.04;
    summary.volumetricTimed = true;
    summary.segments[0] = nxt::engine::SegmentSummary{
        .name = "record",
        .medianMs = 1.0,
        .p95Ms = 2.0,
    };
    summary.segmentCount = 1;

    nxt::renderer::RendererGraphStats graph;
    graph.draws = 4;
    graph.uploadQueueActive = true;
    graph.uploadBytes = 4096;
    graph.uploadCount = 2;
    graph.computeQueueActive = true;
    graph.computeDispatches = 1;

    const std::string frameLine = nxt::engine::formatFrameSummaryLine(summary, graph, true);
    CHECK(frameLine.starts_with("frame: n=3 cpu p50=1.25 p95=2.50ms gpu p50=0.50 p95=0.75ms"));
    CHECK(frameLine.find("fence p50=0.25 p95=0.50ms") != std::string::npos);
    CHECK(frameLine.find("uploadCpu p50=0.25 p95=0.50ms") != std::string::npos);
    CHECK(frameLine.find("uploadGpu p50=0.10 p95=0.20ms") != std::string::npos);
    CHECK(frameLine.find("uploadQueue=on") != std::string::npos);
    CHECK(frameLine.find("computeCpu p50=0.30 p95=0.40ms") != std::string::npos);
    CHECK(frameLine.find("compute p50=0.05 p95=0.10ms") != std::string::npos);
    CHECK(frameLine.find("computeQueue=on") != std::string::npos);
    CHECK(frameLine.find("draws=4") != std::string::npos);

    const std::string timingLine = nxt::engine::formatBenchmarkTimingLine(summary, graph);
    CHECK(timingLine.find("volumetricGpu p50=0.020 p95=0.040ms") != std::string::npos);

    nxt::engine::BenchmarkResult result;
    result.summary = summary;
    graph.volumeMemoryBytes = 4210688;
    const std::string memoryLine = nxt::engine::formatBenchmarkMemoryLine(result, graph);
    CHECK(memoryLine.find("volumeBytes=4210688") != std::string::npos);

    const std::string segments = nxt::engine::formatSegmentsLine(summary, 2);
    CHECK(segments == "record p50=1.00 p95=2.00ms");
}

TEST_CASE("benchmark assets line includes dataset counters (6-C1)") {
    nxt::engine::BenchmarkResult result;
    result.assetTotals.datasetCompleted = 2;
    result.assetTotals.datasetFailed = 1;
    result.assetTotals.datasetUploads = 2;
    result.assetTotals.datasetUploadBytes = 1048576;
    result.assetTotals.datasetUploadDeferred = 3;

    const std::string line = nxt::engine::formatBenchmarkAssetsLine(result);
    CHECK(line.find("datasetCompleted=2") != std::string::npos);
    CHECK(line.find("datasetFailed=1") != std::string::npos);
    CHECK(line.find("datasetUploads=2") != std::string::npos);
    CHECK(line.find("datasetUploadBytes=1048576") != std::string::npos);
    CHECK(line.find("datasetDeferred=3") != std::string::npos);
}

TEST_CASE("benchmark dataset timing line includes request ready and upload phases (6-C4)") {
    nxt::engine::BenchmarkResult result;
    result.datasetTiming.requestLatencyNs = 250000;
    result.datasetTiming.requestToCpuReadyNs = 2500000;
    result.datasetTiming.requestToReadyNs = 5000000;
    result.datasetTiming.uploadNs = 2500000;
    result.datasetTiming.uploadCpuNs = 1500000;
    result.datasetTiming.uploadGpuNs = 800000;
    result.datasetTiming.uploadFrames = 4;

    const std::string line = nxt::engine::formatBenchmarkDatasetTimingLine(result);
    CHECK(line.starts_with("benchmark: dataset timing requestLatency=0.250ms"));
    CHECK(line.find("requestToCpuReady=2.500ms") != std::string::npos);
    CHECK(line.find("ready=5.000ms") != std::string::npos);
    CHECK(line.find("upload=2.500ms") != std::string::npos);
    CHECK(line.find("uploadCpu=1.500ms") != std::string::npos);
    CHECK(line.find("uploadGpu=0.800ms") != std::string::npos);
    CHECK(line.find("uploadFrames=4") != std::string::npos);

    result.peakDatasetCpuBytes = 65536;
    const std::string memoryLine =
        nxt::engine::formatBenchmarkMemoryLine(result, nxt::renderer::RendererGraphStats{});
    CHECK(memoryLine.find("datasetCpuBytes=65536") != std::string::npos);
}

TEST_CASE("benchmark dataset line includes state progress bytes and error (6-C2)") {
    nxt::engine::BenchmarkResult result;
    result.dataset.state = nxt::assets::dataset::DatasetState::Uploading;
    result.dataset.stage = nxt::assets::dataset::DatasetStage::Upload;
    result.dataset.progressKnown = true;
    result.dataset.progress = 0.5f;
    result.dataset.readBytes = 168;
    result.dataset.totalBytes = 168;
    result.dataset.uploadedBytes = 524288;
    result.dataset.totalUploadBytes = 1048576;

    const std::string uploading = nxt::engine::formatBenchmarkDatasetLine(result);
    CHECK(uploading.starts_with("benchmark: dataset state=uploading error=none stage=upload progressKnown=on "));
    CHECK(uploading.find("progress=0.500") != std::string::npos);
    CHECK(uploading.find("readBytes=168") != std::string::npos);
    CHECK(uploading.find("uploadBytes=524288") != std::string::npos);
    CHECK(uploading.find("totalUploadBytes=1048576") != std::string::npos);

    result.dataset.state = nxt::assets::dataset::DatasetState::Failed;
    result.dataset.error = nxt::assets::dataset::DatasetError{
        .code = nxt::assets::dataset::DatasetErrorCode::UploadFailed,
        .stage = nxt::assets::dataset::DatasetStage::Upload,
    };
    const std::string failed = nxt::engine::formatBenchmarkDatasetLine(result);
    CHECK(failed.find("state=failed") != std::string::npos);
    CHECK(failed.find("error=upload_failed") != std::string::npos);
    CHECK(failed.find("errorCategory=upload") != std::string::npos);
    CHECK(failed.find("messageKey=upload_failed") != std::string::npos);
    CHECK(failed.find("recoverable=on") != std::string::npos);
    CHECK(failed.find("id=") != std::string::npos);
    CHECK(failed.find("generation=") != std::string::npos);
}

TEST_CASE("benchmark data parameters line exposes neutral keys and values (6-C5)") {
    nxt::engine::BenchmarkResult result;
    REQUIRE(result.dataParameters.set(nxt::assets::dataset::DataParameterId::RayMarchSteps,
                                      std::int64_t{128})
                .ok());
    REQUIRE(result.dataParameters.set(nxt::assets::dataset::DataParameterId::ColormapPreset,
                                      std::string{"viridis"})
                .ok());
    REQUIRE(result.dataParameters.set(nxt::assets::dataset::DataParameterId::ClippingEnabled, true).ok());

    const std::string line = nxt::engine::formatBenchmarkDataParametersLine(result);
    CHECK(line.starts_with("benchmark: data parameters nxt.data.normalization.min=0"));
    CHECK(line.find("nxt.volume.rayMarchSteps=128") != std::string::npos);
    CHECK(line.find("nxt.tf.colormap=viridis") != std::string::npos);
    CHECK(line.find("nxt.volume.clipping.enabled=on") != std::string::npos);
}

TEST_CASE("benchmark transfer function line includes model key hash and upload state (6-C3)") {
    using namespace nxt::renderer;

    nxt::engine::BenchmarkResult result;
    result.transferFunction = transferFunctionPresetModel(TransferFunctionPreset::Bone);
    result.transferFunctionHash = hashTransferFunctionPreset(TransferFunctionPreset::Bone);
    result.transferFunctionKey = "nxt.tf.bone";
    result.transferFunctionUploadPending = false;
    result.transferFunctionUploadedBytes = 4096;
    result.transferFunctionUploadTotalBytes = 4096;

    const std::string complete = nxt::engine::formatBenchmarkTransferFunctionLine(result);
    CHECK(complete.starts_with("benchmark: transfer function key=nxt.tf.bone hash="));
    CHECK(complete.find("lutWidth=256") != std::string::npos);
    CHECK(complete.find("colormap=grayscale") != std::string::npos);
    CHECK(complete.find("texelColor=off") != std::string::npos);
    CHECK(complete.find("uploadPending=off") != std::string::npos);
    CHECK(complete.find("uploadedBytes=4096") != std::string::npos);
    CHECK(complete.find("totalUploadBytes=4096") != std::string::npos);
    CHECK(complete.find(std::format("{:016x}", result.transferFunctionHash)) != std::string::npos);

    result.transferFunctionUploadPending = true;
    result.transferFunctionUploadedBytes = 1024;
    const std::string pending = nxt::engine::formatBenchmarkTransferFunctionLine(result);
    CHECK(pending.find("uploadPending=on") != std::string::npos);
    CHECK(pending.find("uploadedBytes=1024") != std::string::npos);
}
