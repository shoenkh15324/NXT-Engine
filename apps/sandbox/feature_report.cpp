#include "feature_report.hpp"

#include <cstdint>
#include <format>
#include <fstream>
#include <nxt/engine/features/device_features.hpp>
#include <string>
#include <string_view>

namespace nxt::sandbox {

namespace {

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

[[nodiscard]]
const char* boolJson(bool value) noexcept {
    return value ? "true" : "false";
}

[[nodiscard]]
std::string queueFamilyJson(std::uint32_t family) {
    return (family == graphics::rhi::kInvalidQueueFamily) ? std::string{"null"} : std::to_string(family);
}

} // namespace

std::string deviceFeaturesJsonObject(const graphics::rhi::DeviceFeatures& features) {
    return std::format(
        "{{\"name\":\"{}\",\"api\":\"{}\",\"summary\":\"{}\","
        "\"descriptorIndexing\":{},\"drawIndirect\":{},\"drawIndirectCount\":{},\"shaderDrawParameters\":{},"
        "\"timestamp\":{},"
        "\"limits\":{{\"maxPerStageDescriptorSamplers\":{},"
        "\"maxPerStageDescriptorSampledImages\":{},"
        "\"maxPerStageDescriptorUniformBuffers\":{},"
        "\"maxPerStageDescriptorStorageBuffers\":{},"
        "\"maxPerStageDescriptorStorageImages\":{}}},"
        "\"queues\":{{\"graphicsFamily\":{},\"computeFamily\":{},\"transferFamily\":{}}},"
        "\"support\":{{\"bindless\":{},\"indirect\":{},\"gpuCull\":{},\"multiIndirect\":{},\"timestamp\":{},"
        "\"asyncCompute\":{},\"transferQueue\":{}}},"
        "\"fallback\":{{\"bindless\":\"per-object-descriptor\",\"indirect\":\"per-object-draw\","
        "\"gpuCull\":\"per-object-cull\",\"multiIndirect\":\"single-indirect\",\"timestamp\":\"cpu-timer\","
        "\"asyncCompute\":\"graphics-queue\",\"transferQueue\":\"graphics-queue\"}}}}",
        jsonEscape(features.deviceName), engine::formatApiVersion(features.apiVersion),
        jsonEscape(engine::describeDeviceFeatures(features)), boolJson(features.descriptorIndexing),
        boolJson(features.drawIndirect), boolJson(features.drawIndirectCount),
        boolJson(features.shaderDrawParameters), boolJson(features.timestamp),
        features.maxPerStageDescriptorSamplers,
        features.maxPerStageDescriptorSampledImages, features.maxPerStageDescriptorUniformBuffers,
        features.maxPerStageDescriptorStorageBuffers, features.maxPerStageDescriptorStorageImages,
        queueFamilyJson(features.graphicsQueueFamily), queueFamilyJson(features.dedicatedComputeQueueFamily),
        queueFamilyJson(features.dedicatedTransferQueueFamily), boolJson(features.descriptorIndexing),
        boolJson(features.drawIndirect), boolJson(features.supportsGpuCull()),
        boolJson(features.supportsMultiIndirect()), boolJson(features.timestamp),
        boolJson(features.hasDedicatedComputeQueue()), boolJson(features.hasDedicatedTransferQueue()));
}

bool writeFeatureReportJson(const std::filesystem::path& path, const graphics::rhi::DeviceFeatures& features) {
    const std::string text = std::format("{{\"version\":1,\"device\":{}}}\n", deviceFeaturesJsonObject(features));

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return false;
    }
    output << text;
    return output.good();
}

} // namespace nxt::sandbox
