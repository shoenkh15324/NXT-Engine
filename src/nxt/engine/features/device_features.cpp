#include <format>
#include <nxt/engine/features/device_features.hpp>
#include <string>

namespace nxt::engine {

namespace {

[[nodiscard]]
const char* onOff(bool value) noexcept {
    return value ? "on" : "off";
}

[[nodiscard]]
std::string queueFamilyText(std::uint32_t family) {
    return (family == graphics::rhi::kInvalidQueueFamily) ? std::string{"none"} : std::to_string(family);
}

} // namespace

std::string formatApiVersion(std::uint32_t apiVersion) {
    const std::uint32_t major = (apiVersion >> 22u) & 0x7Fu;
    const std::uint32_t minor = (apiVersion >> 12u) & 0x3FFu;
    const std::uint32_t patch = apiVersion & 0xFFFu;
    return std::format("{}.{}.{}", major, minor, patch);
}

std::string describeDeviceFeatures(const graphics::rhi::DeviceFeatures& features) {
    return std::format(
        "device={} api={} descriptorIndexing={} drawIndirect={} drawIndirectCount={} "
        "shaderDrawParameters={} timestamp={} "
        "maxPerStageDescriptorSamplers={} maxPerStageDescriptorSampledImages={} "
        "maxPerStageDescriptorUniformBuffers={} maxPerStageDescriptorStorageBuffers={} "
        "maxPerStageDescriptorStorageImages={} graphicsQueueFamily={} computeQueueFamily={} transferQueueFamily={} "
        "bindless={} indirect={} gpuCull={} multiIndirect={} asyncCompute={} transferQueue={} "
        "bindlessFallback=per-object-descriptor indirectFallback=per-object-draw "
        "gpuCullFallback=per-object-cull multiIndirectFallback=single-indirect timestampFallback=cpu-timer "
        "asyncComputeFallback=graphics-queue transferQueueFallback=graphics-queue",
        features.deviceName, formatApiVersion(features.apiVersion), onOff(features.descriptorIndexing),
        onOff(features.drawIndirect), onOff(features.drawIndirectCount), onOff(features.shaderDrawParameters),
        onOff(features.timestamp), features.maxPerStageDescriptorSamplers,
        features.maxPerStageDescriptorSampledImages, features.maxPerStageDescriptorUniformBuffers,
        features.maxPerStageDescriptorStorageBuffers, features.maxPerStageDescriptorStorageImages,
        queueFamilyText(features.graphicsQueueFamily), queueFamilyText(features.dedicatedComputeQueueFamily),
        queueFamilyText(features.dedicatedTransferQueueFamily), onOff(features.descriptorIndexing),
        onOff(features.drawIndirect), onOff(features.supportsGpuCull()), onOff(features.supportsMultiIndirect()),
        onOff(features.hasDedicatedComputeQueue()), onOff(features.hasDedicatedTransferQueue()));
}

} // namespace nxt::engine
