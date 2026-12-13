#include <format>
#include <nxt/engine/render_features.hpp>

namespace nxt::engine {

std::string describeRenderFeatures(const RenderFeatures& features) {
    const auto onOff = [](bool value) { return value ? "on" : "off"; };
    return std::format("culling={} depth={} transform={} camera={} projection={} view={} control={} profiler={}",
                       onOff(features.culling), onOff(features.depthEnabled), onOff(features.transformEnabled),
                       onOff(features.cameraEnabled), onOff(features.projectionEnabled),
                       (features.projectionMode == ProjectionMode::Orthographic) ? "2d" : "perspective",
                       onOff(features.cameraControl), onOff(features.profiler));
}

} // namespace nxt::engine
