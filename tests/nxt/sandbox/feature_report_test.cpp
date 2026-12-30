#include "benchmark_report.hpp"
#include "feature_report.hpp"
#include "options.hpp"

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

bool parse(std::vector<std::string>& storage, const std::vector<const char*>& args, nxt::sandbox::Options& out) {
    storage.assign(args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& text : storage) {
        argv.push_back(text.data());
    }
    return nxt::sandbox::parseArguments(static_cast<int>(argv.size()), argv.data(), out);
}

nxt::graphics::rhi::DeviceFeatures sampleFeatures() {
    nxt::graphics::rhi::DeviceFeatures features;
    features.deviceName = "Test GPU";
    features.apiVersion = (1u << 22u) | (3u << 12u);
    features.descriptorIndexing = false;
    features.drawIndirect = true;
    features.drawIndirectCount = true;
    features.shaderDrawParameters = true;
    features.timestamp = true;
    features.maxPerStageDescriptorSamplers = 32;
    features.maxPerStageDescriptorSampledImages = 128;
    features.maxPerStageDescriptorUniformBuffers = 16;
    features.maxPerStageDescriptorStorageBuffers = 8;
    features.maxPerStageDescriptorStorageImages = 4;
    features.graphicsQueueFamily = 0;
    features.dedicatedComputeQueueFamily = nxt::graphics::rhi::kInvalidQueueFamily;
    features.dedicatedTransferQueueFamily = 2;
    return features;
}

} // namespace

TEST_CASE("sandbox --feature-report is parsed and isolated (5-A0)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--feature-report", "features.json"}, options));
        CHECK(options.featureReportPath == "features.json");
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--feature-report", ""}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--benchmark", "--feature-report", "features.json"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--stress", "--feature-report", "features.json"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--mesh", "a.gltf", "--feature-report", "features.json"}, options));
    }
}

TEST_CASE("feature report json uses DeviceFeatures values and fallback keys (5-A0)") {
    const nxt::graphics::rhi::DeviceFeatures features = sampleFeatures();
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_feature_report_5a0_test.json";

    REQUIRE(nxt::sandbox::writeFeatureReportJson(path, features));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"version\":1,\"device\":{"));
    CHECK(json.find("\"name\":\"Test GPU\"") != std::string::npos);
    CHECK(json.find("\"api\":\"1.3.0\"") != std::string::npos);
    CHECK(json.find("\"descriptorIndexing\":false") != std::string::npos);
    CHECK(json.find("\"drawIndirect\":true") != std::string::npos);
    CHECK(json.find("\"drawIndirectCount\":true") != std::string::npos);
    CHECK(json.find("\"shaderDrawParameters\":true") != std::string::npos);
    CHECK(json.find("\"maxPerStageDescriptorSampledImages\":128") != std::string::npos);
    CHECK(json.find("\"computeFamily\":null") != std::string::npos);
    CHECK(json.find("\"transferFamily\":2") != std::string::npos);
    CHECK(json.find("\"bindless\":false") != std::string::npos);
    CHECK(json.find("\"gpuCull\":true") != std::string::npos);
    CHECK(json.find("\"multiIndirect\":true") != std::string::npos);
    CHECK(json.find("\"bindless\":\"per-object-descriptor\"") != std::string::npos);
    CHECK(json.find("\"gpuCull\":\"per-object-cull\"") != std::string::npos);
    CHECK(json.find("\"multiIndirect\":\"single-indirect\"") != std::string::npos);
    CHECK(json.find("\"asyncCompute\":\"graphics-queue\"") != std::string::npos);
    CHECK(json.find("timestampFallback=cpu-timer") != std::string::npos);
    CHECK(json.find("\"summary\":\"") != std::string::npos);
    CHECK(json.ends_with("}}\n"));
}

TEST_CASE("benchmark report json includes device feature judgment (5-A0)") {
    nxt::sandbox::Options options;
    options.features.asyncCompute = true;
    options.features.transferQueue = true;
    nxt::engine::BenchmarkResult result;
    result.summary.queueWaitMs = 1.25;
    result.summary.queueWaitP95Ms = 2.5;
    nxt::sandbox::BenchmarkReportInfo info;
    info.deviceFeatures = sampleFeatures();
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_5a0_device_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.find("\"deviceFeatures\":\"device=Test GPU") != std::string::npos);
    CHECK(json.find("\"device\":{\"name\":\"Test GPU\"") != std::string::npos);
    CHECK(json.find("\"drawIndirect\":true") != std::string::npos);
    CHECK(json.find("\"bindlessFallback\"") == std::string::npos);
    CHECK(json.find("\"bindless\":\"per-object-descriptor\"") != std::string::npos);
    CHECK(json.find("\"asyncCompute\":\"on\"") != std::string::npos);
    CHECK(json.find("\"transferQueue\":\"on\"") != std::string::npos);
    CHECK(json.find("\"queueMs\":{\"p50\":1.250,\"p95\":2.500}") != std::string::npos);
}
