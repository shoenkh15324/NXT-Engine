#include <nxt/renderer/frame/frame_context.hpp>

namespace nxt::renderer {

const char* environmentPresetName(EnvironmentPreset preset) noexcept {
    switch (preset) {
        case EnvironmentPreset::Dark:
            return "dark";
        case EnvironmentPreset::Neutral:
            return "neutral";
        case EnvironmentPreset::Scientific:
            return "scientific";
    }
    return "dark";
}

const char* skyboxModeName(SkyboxMode mode) noexcept {
    switch (mode) {
        case SkyboxMode::Procedural:
            return "procedural";
        case SkyboxMode::Cubemap:
            return "cubemap";
        case SkyboxMode::Off:
            return "off";
    }
    return "procedural";
}

const char* volumeTransferPresetName(VolumeTransferPreset preset) noexcept {
    switch (preset) {
        case VolumeTransferPreset::Texel:
            return "texel";
        case VolumeTransferPreset::BlueRed:
            return "blue-red";
        case VolumeTransferPreset::Blackbody:
            return "blackbody";
        case VolumeTransferPreset::Grayscale:
            return "grayscale";
    }
    return "blue-red";
}

rhi::RenderPassDesc makeRenderPassDesc(const FrameContext& context, rhi::ClearColor clearColor) noexcept {
    return rhi::RenderPassDesc{
        .color = context.color,
        .colorFormat = context.colorFormat,
        .extent = context.extent,
        .clearColor = clearColor,
        .depth = context.depth,
        .depthFormat = context.depthFormat,
    };
}

bool needsChannelSwap(rhi::Format targetFormat, rhi::Format contextFormat) noexcept {
    if (targetFormat == contextFormat) {
        return false;
    }
    switch (targetFormat) {
        case rhi::Format::R8G8B8A8Unorm:
        case rhi::Format::R8G8B8A8Srgb:
        case rhi::Format::B8G8R8A8Unorm:
        case rhi::Format::B8G8R8A8Srgb:
            return true;
        default:
            return false;
    }
}

} // namespace nxt::renderer
