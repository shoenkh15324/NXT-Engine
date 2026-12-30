#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/engine/features/device_features.hpp>
#include <string>

TEST_CASE("DeviceFeatures defaults are unsupported with explicit fallback keys (5-A0)") {
    const nxt::graphics::rhi::DeviceFeatures features;
    CHECK_FALSE(features.descriptorIndexing);
    CHECK_FALSE(features.drawIndirect);
    CHECK_FALSE(features.drawIndirectCount);
    CHECK_FALSE(features.shaderDrawParameters);
    CHECK_FALSE(features.timestamp);
    CHECK_FALSE(features.hasDedicatedComputeQueue());
    CHECK_FALSE(features.hasDedicatedTransferQueue());
    CHECK_FALSE(features.supportsGpuCull());
    CHECK_FALSE(features.supportsMultiIndirect());
    CHECK(features.graphicsQueueFamily == nxt::graphics::rhi::kInvalidQueueFamily);

    const std::string line = nxt::engine::describeDeviceFeatures(features);
    CHECK(line.find("bindless=off") != std::string::npos);
    CHECK(line.find("bindlessFallback=per-object-descriptor") != std::string::npos);
    CHECK(line.find("indirect=off") != std::string::npos);
    CHECK(line.find("indirectFallback=per-object-draw") != std::string::npos);
    CHECK(line.find("drawIndirectCount=off") != std::string::npos);
    CHECK(line.find("shaderDrawParameters=off") != std::string::npos);
    CHECK(line.find("gpuCull=off") != std::string::npos);
    CHECK(line.find("gpuCullFallback=per-object-cull") != std::string::npos);
    CHECK(line.find("multiIndirect=off") != std::string::npos);
    CHECK(line.find("multiIndirectFallback=single-indirect") != std::string::npos);
    CHECK(line.find("timestamp=off") != std::string::npos);
    CHECK(line.find("timestampFallback=cpu-timer") != std::string::npos);
    CHECK(line.find("asyncCompute=off") != std::string::npos);
    CHECK(line.find("asyncComputeFallback=graphics-queue") != std::string::npos);
    CHECK(line.find("transferQueue=off") != std::string::npos);
    CHECK(line.find("transferQueueFallback=graphics-queue") != std::string::npos);
}

TEST_CASE("describeDeviceFeatures reports detected values (5-A0)") {
    nxt::graphics::rhi::DeviceFeatures features;
    features.deviceName = "Test GPU";
    features.apiVersion = (1u << 22u) | (3u << 12u);
    features.descriptorIndexing = true;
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
    features.dedicatedComputeQueueFamily = 2;
    features.dedicatedTransferQueueFamily = 3;

    const std::string line = nxt::engine::describeDeviceFeatures(features);
    CHECK(line.find("device=Test GPU") != std::string::npos);
    CHECK(line.find("api=1.3.0") != std::string::npos);
    CHECK(line.find("descriptorIndexing=on") != std::string::npos);
    CHECK(line.find("drawIndirect=on") != std::string::npos);
    CHECK(line.find("timestamp=on") != std::string::npos);
    CHECK(line.find("maxPerStageDescriptorSampledImages=128") != std::string::npos);
    CHECK(line.find("graphicsQueueFamily=0") != std::string::npos);
    CHECK(line.find("computeQueueFamily=2") != std::string::npos);
    CHECK(line.find("transferQueueFamily=3") != std::string::npos);
    CHECK(line.find("bindless=on") != std::string::npos);
    CHECK(line.find("indirect=on") != std::string::npos);
    CHECK(line.find("drawIndirectCount=on") != std::string::npos);
    CHECK(line.find("shaderDrawParameters=on") != std::string::npos);
    CHECK(line.find("gpuCull=on") != std::string::npos);
    CHECK(line.find("multiIndirect=on") != std::string::npos);
    CHECK(features.supportsGpuCull());
    CHECK(features.supportsMultiIndirect());
    CHECK(line.find("asyncCompute=on") != std::string::npos);
    CHECK(line.find("transferQueue=on") != std::string::npos);
    CHECK(line.find("timestampFallback=cpu-timer") != std::string::npos);
}
