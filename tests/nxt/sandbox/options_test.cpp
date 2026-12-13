#include "options.hpp"

#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

bool parse(std::vector<std::string>& storage, const std::vector<const char*>& args, nxt::sandbox::Options& out) {
    storage.assign(args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& text : storage) {
        argv.push_back(text.data());
    }
    return nxt::sandbox::parseArguments(static_cast<int>(argv.size()), argv.data(), out);
}

} // namespace

TEST_CASE("sandbox options default to the product features (3-D0-1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox"}, options));
    CHECK(options.features.culling);
    CHECK(options.features.depthEnabled);
    CHECK(options.features.transformEnabled);
    CHECK(options.features.cameraEnabled);
    CHECK(options.features.projectionEnabled);
    CHECK_FALSE(options.features.cameraControl);
    CHECK(options.features.profiler);
}

TEST_CASE("sandbox feature switches share one definition (3-D0-1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--culling", "off", "--transform", "off", "--depth", "off"}, options));
    CHECK_FALSE(options.features.culling);
    CHECK_FALSE(options.features.transformEnabled);
    CHECK_FALSE(options.features.depthEnabled);
    CHECK(options.transformSpecified);
}

TEST_CASE("sandbox valid values are applied (3-D0-1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(
        storage,
        {"sandbox", "--benchmark", "--frames", "300", "--warmup", "60", "--fov", "75", "--near", "0.5", "--far", "200"},
        options));
    CHECK(options.benchmark);
    CHECK(options.benchmarkFrames == 300);
    CHECK(options.benchmarkWarmup == 60);
    CHECK(options.fovSpecified);
    CHECK(options.nearSpecified);
    CHECK(options.farSpecified);
}

TEST_CASE("sandbox unknown and invalid arguments are rejected (3-D0-1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    CHECK_FALSE(parse(storage, {"sandbox", "--nope"}, options));
    CHECK_FALSE(parse(storage, {"sandbox", "--culling", "maybe"}, options));
    CHECK_FALSE(parse(storage, {"sandbox", "--objects", "0"}, options));
    CHECK_FALSE(parse(storage, {"sandbox", "--objects"}, options));
    CHECK_FALSE(parse(storage, {"sandbox", "--fov", "-10"}, options));
}

TEST_CASE("sandbox invalid combinations are rejected (3-D0-1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    // --frames는 --benchmark 없이 거부한다.
    CHECK_FALSE(parse(storage, {"sandbox", "--frames", "10"}, options));
    // --camera-motion은 --benchmark 없이 거부한다.
    CHECK_FALSE(parse(storage, {"sandbox", "--camera-motion", "move"}, options));
    // --transform은 clip 공간 월드(--objects)와 거부한다.
    CHECK_FALSE(parse(storage, {"sandbox", "--objects", "10", "--transform", "off"}, options));
    // --fov는 clip 공간 월드와 거부한다.
    CHECK_FALSE(parse(storage, {"sandbox", "--objects", "10", "--fov", "75"}, options));
    // --camera off에서는 카메라 이동을 거부한다.
    CHECK_FALSE(parse(storage, {"sandbox", "--camera", "off", "--camera-move", "1", "0", "0"}, options));
}

TEST_CASE("sandbox capture flags are parsed (3-D0-2)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--benchmark", "--capture-frame", "359", "--capture", "out.ppm", "--frame-hash"},
                  options));
    REQUIRE(options.captureFrame.has_value());
    CHECK(*options.captureFrame == 359);
    CHECK(options.capturePath == "out.ppm");
    CHECK(options.frameHash);
}

TEST_CASE("sandbox capture frame must be inside benchmark range (3-D0-2)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    CHECK_FALSE(parse(storage, {"sandbox", "--benchmark", "--capture-frame", "660"}, options));
}
