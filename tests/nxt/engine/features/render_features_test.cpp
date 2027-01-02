#include <doctest/doctest.h>
#include <nxt/engine/engine.hpp>

TEST_CASE("RenderFeatures defaults are the product defaults (3-D0-1)") {
    const nxt::engine::RenderFeatures features;
    CHECK(features.culling);
    CHECK(features.depthEnabled);
    CHECK(features.transformEnabled);
    CHECK(features.cameraEnabled);
    CHECK(features.projectionEnabled);
    CHECK(features.projectionMode == nxt::engine::ProjectionMode::Perspective);
    CHECK_FALSE(features.cameraControl);
    CHECK(features.profiler);
    CHECK_FALSE(features.multipass);
    CHECK(features.skybox == nxt::renderer::SkyboxMode::Cubemap);
    CHECK(features.ibl);
    CHECK(features.grid);
    CHECK(features.environmentPreset == nxt::renderer::EnvironmentPreset::Dark);
    CHECK(features.gridScale == doctest::Approx(1.0f));
    CHECK(features.lighting);
    CHECK_FALSE(features.shadow);
    CHECK(features.shadowSize == 2048u);
    CHECK(features.shadowPcf);                         // 4-C2
    CHECK_FALSE(features.instancing);                  // 4-D1
    CHECK_FALSE(features.multiDraw);                   // 5-A3
    CHECK(features.bindless);                          // 5-A4
    CHECK_FALSE(features.indirect);                    // 5-B2
    CHECK_FALSE(features.gpuCull);                     // 5-C4
    CHECK_FALSE(features.indirectVerify);              // 5-C4
    CHECK_FALSE(features.multiIndirect);               // 5-C5
    CHECK_FALSE(features.asyncCompute);                // 5-C1
    CHECK_FALSE(features.transferQueue);               // 5-C1
    CHECK(features.postprocess);                       // 5-D4
    CHECK(features.exposure == doctest::Approx(1.0f)); // 5-D4
    CHECK(features.compute); // 6-A2
    CHECK(features.particleCount == 1024u); // 6-A4
    CHECK(features.volumetric); // 6-B2
    CHECK(features.rayMarchSteps == 64u);   // 6-B2
    CHECK(features.volumeSize == 32u);      // 6-B4
    CHECK(features.transferPreset == nxt::renderer::VolumeTransferPreset::BlueRed); // 6-B3
    CHECK_FALSE(features.data);                    // 6-C1
    CHECK(features.iblIrradianceSize == 32u);    // 5-D5
    CHECK(features.iblPrefilterSize == 128u);    // 5-D5
    CHECK(features.iblPrefilterMipLevels == 5u); // 5-D5
    CHECK(features.iblBrdfLutSize == 512u);      // 5-D5
}

TEST_CASE("describeRenderFeatures is the single settings line (3-D0-1)") {
    const nxt::engine::RenderFeatures features;
    CHECK(nxt::engine::describeRenderFeatures(features) ==
          "culling=on depth=on transform=on camera=on projection=on view=perspective control=off profiler=on "
          "multipass=off skybox=cubemap ibl=on grid=on env=dark gridScale=1 lighting=on shadow=off shadowSize=2048 "
          "shadowPcf=on "
          "instancing=off multidraw=off bindless=on indirect=off gpuCull=off indirectVerify=off multiIndirect=off "
          "asyncCompute=off transferQueue=off postprocess=on exposure=1 compute=on particles=1024 volumetric=on "
          "rayMarchSteps=64 volumeSize=32 tf=blue-red data=off");

    nxt::engine::RenderFeatures custom = features;
    custom.culling = false;
    custom.depthEnabled = false;
    custom.projectionMode = nxt::engine::ProjectionMode::Orthographic;
    custom.multipass = true;
    custom.skybox = nxt::renderer::SkyboxMode::Off;
    custom.ibl = false;
    custom.environmentPreset = nxt::renderer::EnvironmentPreset::Scientific;
    custom.gridScale = 10.0f;
    custom.lighting = false;
    custom.shadow = true;
    custom.shadowSize = 4096u;
    custom.shadowPcf = false;
    custom.instancing = true;
    custom.multiDraw = true;
    custom.bindless = false;
    custom.indirect = true;
    custom.gpuCull = true;
    custom.indirectVerify = true;
    custom.multiIndirect = true;
    custom.asyncCompute = true;
    custom.transferQueue = true;
    custom.postprocess = false;
    custom.compute = false;
    custom.particleCount = 4096u;
    custom.exposure = 2.5f;
    custom.volumetric = false; // 6-B2
    custom.rayMarchSteps = 256u; // 6-B2
    custom.volumeSize = 64u; // 6-B4
    custom.transferPreset = nxt::renderer::VolumeTransferPreset::Blackbody; // 6-B3
    custom.data = true; // 6-C1
    CHECK(nxt::engine::describeRenderFeatures(custom).find("culling=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("depth=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("view=2d") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("multipass=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("skybox=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("ibl=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("env=scientific") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("gridScale=10") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("lighting=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("shadow=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("shadowSize=4096") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("shadowPcf=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("instancing=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("multidraw=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("bindless=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("indirect=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("gpuCull=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("indirectVerify=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("multiIndirect=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("asyncCompute=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("transferQueue=on") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("postprocess=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("compute=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("particles=4096") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("volumetric=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("rayMarchSteps=256") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("volumeSize=64") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("tf=blackbody") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("exposure=2.5") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("data=on") != std::string::npos);

    custom.transferPreset = nxt::renderer::VolumeTransferPreset::Bone; // 6-C3
    CHECK(nxt::engine::describeRenderFeatures(custom).find("tf=bone") != std::string::npos);
}

TEST_CASE("RenderFeatures defaults agree with the neutral data parameter descriptors (6-C5)") {
    using namespace nxt::assets::dataset;

    const nxt::engine::RenderFeatures features{};
    nxt::assets::dataset::DataParameterState state;
    CHECK(std::get<std::int64_t>(state.value(DataParameterId::RayMarchSteps)) ==
          static_cast<std::int64_t>(features.rayMarchSteps));
    CHECK(std::get<std::int64_t>(state.value(DataParameterId::VolumeSize)) ==
          static_cast<std::int64_t>(features.volumeSize));
    CHECK(std::get<std::string>(state.value(DataParameterId::TransferFunctionPreset)) ==
          std::string{nxt::renderer::volumeTransferPresetName(features.transferPreset)});
    CHECK(std::get<std::string>(state.value(DataParameterId::ColormapPreset)) == "blue-red");
}
