#include <format>
#include <nxt/engine/features/render_features.hpp>
#include <string_view>

namespace nxt::engine {

namespace {

[[nodiscard]]
const char* onOff(bool value) noexcept {
    return value ? "on" : "off";
}

} // namespace

std::string describeRenderFeatures(const RenderFeatures& features) {
    std::string line;
    line.reserve(384);

    const auto append = [&line](std::string_view key, std::string_view value) {
        if (!line.empty()) {
            line.push_back(' ');
        }
        line += key;
        line.push_back('=');
        line += value;
    };

    append("culling", onOff(features.culling));
    append("depth", onOff(features.depthEnabled));
    append("transform", onOff(features.transformEnabled));
    append("camera", onOff(features.cameraEnabled));
    append("projection", onOff(features.projectionEnabled));
    append("view", (features.projectionMode == ProjectionMode::Orthographic) ? "2d" : "perspective");
    append("control", onOff(features.cameraControl));
    append("profiler", onOff(features.profiler));
    append("multipass", onOff(features.multipass));
    append("skybox", renderer::skyboxModeName(features.skybox));
    append("ibl", onOff(features.ibl));
    append("grid", onOff(features.grid));
    append("env", renderer::environmentPresetName(features.environmentPreset));
    append("gridScale", std::format("{:.3g}", features.gridScale));
    append("lighting", onOff(features.lighting));
    append("shadow", onOff(features.shadow));
    append("shadowSize", std::format("{}", features.shadowSize));
    append("shadowPcf", onOff(features.shadowPcf));
    append("instancing", onOff(features.instancing));
    append("multidraw", onOff(features.multiDraw));
    append("bindless", onOff(features.bindless));
    append("indirect", onOff(features.indirect));
    append("gpuCull", onOff(features.gpuCull));
    append("indirectVerify", onOff(features.indirectVerify));
    append("multiIndirect", onOff(features.multiIndirect));
    append("asyncCompute", onOff(features.asyncCompute));
    append("transferQueue", onOff(features.transferQueue));
    append("postprocess", onOff(features.postprocess));
    append("exposure", std::format("{:.3g}", features.exposure));
    append("compute", onOff(features.compute));
    append("particles", std::format("{}", features.particleCount));
    append("volumetric", onOff(features.volumetric));
    append("rayMarchSteps", std::format("{}", features.rayMarchSteps));
    append("volumeSize", std::format("{}", features.volumeSize));
    append("tf", renderer::volumeTransferPresetName(features.transferPreset));
    append("data", onOff(features.data));

    return line;
}

} // namespace nxt::engine
