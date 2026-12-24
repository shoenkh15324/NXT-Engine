#include <format>
#include <nxt/engine/render_features.hpp>

namespace nxt::engine {

std::string describeRenderFeatures(const RenderFeatures& features) {
    const auto onOff = [](bool value) { return value ? "on" : "off"; };
    return std::format(
        "culling={} depth={} transform={} camera={} projection={} view={} control={} profiler={} multipass={} "
        "skybox={} grid={} env={} gridScale={:.3g} lighting={} shadow={} shadowSize={} shadowPcf={} instancing={} "
        "multidraw={} bindless={} indirect={}",
        onOff(features.culling), onOff(features.depthEnabled), onOff(features.transformEnabled),
        onOff(features.cameraEnabled), onOff(features.projectionEnabled),
        (features.projectionMode == ProjectionMode::Orthographic) ? "2d" : "perspective", onOff(features.cameraControl),
        onOff(features.profiler), onOff(features.multipass), onOff(features.skybox), onOff(features.grid),
        renderer::environmentPresetName(features.environmentPreset), features.gridScale, onOff(features.lighting),
        onOff(features.shadow), features.shadowSize, onOff(features.shadowPcf), onOff(features.instancing),
        onOff(features.multiDraw), onOff(features.bindless), onOff(features.indirect));
}

} // namespace nxt::engine
