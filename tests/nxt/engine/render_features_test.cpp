#include <doctest/doctest.h>
#include <nxt/engine/engine.hpp>

TEST_CASE("RenderFeatures defaults are the product defaults (3-D0-1)") {
    const nxt::engine::RenderFeatures features;
    CHECK(features.culling);
    CHECK(features.depthEnabled);
    CHECK(features.transformEnabled);
    CHECK(features.cameraEnabled);
    CHECK(features.projectionEnabled);
    CHECK_FALSE(features.cameraControl);
    CHECK(features.profiler);
}

TEST_CASE("describeRenderFeatures is the single settings line (3-D0-1)") {
    const nxt::engine::RenderFeatures features;
    CHECK(nxt::engine::describeRenderFeatures(features) ==
          "culling=on depth=on transform=on camera=on projection=on control=off profiler=on");

    nxt::engine::RenderFeatures custom = features;
    custom.culling = false;
    custom.depthEnabled = false;
    CHECK(nxt::engine::describeRenderFeatures(custom).find("culling=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("depth=off") != std::string::npos);
}
