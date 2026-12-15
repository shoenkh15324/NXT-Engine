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
}

TEST_CASE("describeRenderFeatures is the single settings line (3-D0-1)") {
    const nxt::engine::RenderFeatures features;
    CHECK(nxt::engine::describeRenderFeatures(features) ==
          "culling=on depth=on transform=on camera=on projection=on view=perspective control=off profiler=on "
          "multipass=off");

    nxt::engine::RenderFeatures custom = features;
    custom.culling = false;
    custom.depthEnabled = false;
    custom.projectionMode = nxt::engine::ProjectionMode::Orthographic;
    custom.multipass = true;
    CHECK(nxt::engine::describeRenderFeatures(custom).find("culling=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("depth=off") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("view=2d") != std::string::npos);
    CHECK(nxt::engine::describeRenderFeatures(custom).find("multipass=on") != std::string::npos);
}
