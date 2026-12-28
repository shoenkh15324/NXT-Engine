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

} // namespace nxt::renderer
