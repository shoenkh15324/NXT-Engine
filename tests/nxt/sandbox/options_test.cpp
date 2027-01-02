#include "benchmark_report.hpp"
#include "options.hpp"

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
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

TEST_CASE("sandbox options default to the latest product features (3-D0-1)") {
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
    CHECK(options.features.multipass);
    CHECK(options.features.skybox == nxt::renderer::SkyboxMode::Cubemap);
    CHECK(options.features.ibl);
    CHECK(options.features.grid);
    CHECK(options.features.gridScale == doctest::Approx(1.0f));
    CHECK(options.features.lighting);
    CHECK(options.features.shadow);
    CHECK(options.features.shadowSize == 2048u);
    CHECK(options.features.shadowPcf);
    CHECK(options.features.instancing);
    CHECK_FALSE(options.features.multiDraw);
    CHECK(options.features.bindless);
    CHECK_FALSE(options.features.indirect);
    CHECK_FALSE(options.features.multiIndirect);
    CHECK_FALSE(options.features.asyncCompute);
    CHECK_FALSE(options.features.transferQueue);
    CHECK(options.features.postprocess);
    CHECK(options.features.exposure == doctest::Approx(1.0f));
    CHECK(options.features.compute); // 6-A2
    CHECK(options.features.particleCount == 1024u); // 6-A4
    CHECK(options.features.volumetric); // 6-B2
    CHECK(options.features.rayMarchSteps == 64u); // 6-B2
    CHECK(options.features.volumeSize == 32u); // 6-B4
    CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::BlueRed); // 6-B3
    CHECK_FALSE(options.features.data); // 6-C1
    CHECK(options.dataPath.empty()); // 6-C1
}

TEST_CASE("sandbox feature switches share one definition (3-D0-1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--culling", "off", "--transform", "off", "--depth", "off", "--multipass", "on",
                   "--skybox", "off", "--grid", "off", "--env", "scientific", "--grid-scale", "10"},
                  options));
    CHECK_FALSE(options.features.culling);
    CHECK_FALSE(options.features.transformEnabled);
    CHECK_FALSE(options.features.depthEnabled);
    CHECK(options.features.multipass);
    CHECK(options.features.skybox == nxt::renderer::SkyboxMode::Off);
    CHECK_FALSE(options.features.grid);
    CHECK(options.features.environmentPreset == nxt::renderer::EnvironmentPreset::Scientific);
    CHECK(options.features.gridScale == doctest::Approx(10.0f));
    CHECK(options.transformSpecified);
}

TEST_CASE("sandbox skybox modes and ibl switch are parsed (5-D1)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--skybox", "procedural"}, options));
        CHECK(options.features.skybox == nxt::renderer::SkyboxMode::Procedural);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--skybox", "cubemap"}, options));
        CHECK(options.features.skybox == nxt::renderer::SkyboxMode::Cubemap);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--skybox", "off"}, options));
        CHECK(options.features.skybox == nxt::renderer::SkyboxMode::Off);
    }
    {
        // 기존 스크립트 호환: on은 절차적 하늘이다.
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--skybox", "on"}, options));
        CHECK(options.features.skybox == nxt::renderer::SkyboxMode::Procedural);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--ibl", "off"}, options));
        CHECK_FALSE(options.features.ibl);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--ibl", "on"}, options));
        CHECK(options.features.ibl);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--skybox", "maybe"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--ibl", "maybe"}, options));
    }
}

TEST_CASE("sandbox IBL resolution sweep options are parsed (5-D5)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--ibl-irradiance-size", "16", "--ibl-prefilter-size", "64", "--ibl-prefilter-mips", "4",
                   "--ibl-brdf-size", "256"},
                  options));
    CHECK(options.features.iblIrradianceSize == 16u);
    CHECK(options.features.iblPrefilterSize == 64u);
    CHECK(options.features.iblPrefilterMipLevels == 4u);
    CHECK(options.features.iblBrdfLutSize == 256u);
    CHECK_FALSE(parse(storage, {"sandbox", "--ibl-prefilter-size", "0"}, options));
}

TEST_CASE("sandbox compute switch is parsed (6-A1)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        CHECK(options.features.compute);
        REQUIRE(parse(storage, {"sandbox", "--compute", "on"}, options));
        CHECK(options.features.compute);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--compute", "off"}, options));
        CHECK_FALSE(options.features.compute);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--compute", "maybe"}, options));
    }
}

TEST_CASE("sandbox particle count is parsed (6-A4)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        CHECK(options.features.particleCount == 1024u);
        REQUIRE(parse(storage, {"sandbox", "--particles", "4096"}, options));
        CHECK(options.features.particleCount == 4096u);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--particles", "0"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--particles", "many"}, options));
    }
}

TEST_CASE("sandbox volume transfer function is parsed (6-B3)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--tf", "blackbody"}, options));
        CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::Blackbody);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--tf", "grayscale"}, options));
        CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::Grayscale);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--tf", "texel"}, options));
        CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::Texel);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--tf", "bone"}, options));
        CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::Bone);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--tf", "soft-tissue"}, options));
        CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::SoftTissue);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--tf", "air"}, options));
        CHECK(options.features.transferPreset == nxt::renderer::VolumeTransferPreset::Air);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--tf", "rainbow"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "off", "--tf", "blue-red"}, options));
    }
}

TEST_CASE("sandbox TF LUT upload budget is parsed and validated (6-C3)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--volumetric", "on", "--tf-upload-bytes", "1024"}, options));
        CHECK(options.tfUploadBytesPerFrame == 1024u);
        CHECK(options.tfUploadBytesSpecified);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "on", "--tf-upload-bytes", "8"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "on", "--tf-upload-bytes", "0"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "on", "--tf-upload-bytes", "fast"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "off", "--tf-upload-bytes", "1024"}, options));
    }
}

TEST_CASE("sandbox volume resolution is parsed (6-B4)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--volume-size", "64"}, options));
        CHECK(options.features.volumeSize == 64u);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--volume-size", "16"}, options));
        CHECK(options.features.volumeSize == 16u);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--volume-size", "0"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volume-size", "4"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volume-size", "256"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volume-size", "many"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "off", "--volume-size", "32"}, options));
    }
}

TEST_CASE("sandbox volumetric switches are parsed (6-B2)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        CHECK(options.features.volumetric);
        CHECK(options.features.rayMarchSteps == 64u);
        REQUIRE(parse(storage, {"sandbox", "--volumetric", "off"}, options));
        CHECK_FALSE(options.features.volumetric);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--volumetric", "on"}, options));
        CHECK(options.features.volumetric);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "maybe"}, options));
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--ray-march-steps", "256"}, options));
        CHECK(options.features.rayMarchSteps == 256u);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--ray-march-steps", "0"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--ray-march-steps", "4"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--ray-march-steps", "600"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--ray-march-steps", "many"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "off", "--ray-march-steps", "64"}, options));
    }
}

TEST_CASE("sandbox postprocess and exposure options are parsed (5-D4)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--postprocess", "off", "--exposure", "1.5"}, options));
        CHECK_FALSE(options.features.postprocess);
        CHECK(options.features.exposure == doctest::Approx(1.5f));
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--postprocess", "on"}, options));
        CHECK(options.features.postprocess);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--postprocess", "maybe"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--exposure", "-1"}, options));
    }
}

TEST_CASE("sandbox lighting switch is parsed (4-B3)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--lighting", "off"}, options));
    CHECK_FALSE(options.features.lighting);
    CHECK_FALSE(parse(storage, {"sandbox", "--lighting", "maybe"}, options));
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
    CHECK_FALSE(parse(storage, {"sandbox", "--env", "foo"}, options));
    CHECK_FALSE(parse(storage, {"sandbox", "--grid-scale", "0"}, options));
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

TEST_CASE("sandbox absolute camera is parsed with defaults (3-D1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--camera-eye", "1", "2", "5"}, options));
    CHECK(options.cameraEyeSpecified);
    CHECK(options.cameraEye.x == doctest::Approx(1.0f));
    CHECK(options.cameraEye.z == doctest::Approx(5.0f));
    // 지정하지 않은 축은 기본 카메라 값을 유지한다.
    CHECK_FALSE(options.cameraTargetSpecified);
    CHECK(options.cameraTarget.y == doctest::Approx(0.0f));
}

TEST_CASE("sandbox absolute camera rejects invalid combinations (3-D1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    // 상대 이동과 동시 지정 거부.
    CHECK_FALSE(parse(storage, {"sandbox", "--camera-eye", "1", "2", "3", "--camera-move", "1", "0", "0"}, options));
    // --camera off 거부.
    CHECK_FALSE(parse(storage, {"sandbox", "--camera", "off", "--camera-eye", "1", "2", "3"}, options));
    // clip 월드 거부.
    CHECK_FALSE(parse(storage, {"sandbox", "--objects", "10", "--camera-eye", "1", "2", "3"}, options));
}

TEST_CASE("sandbox scene kind must match world selection (3-D1)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--scene", "mesh"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--scene", "demo", "--mesh", "a.gltf"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK(parse(storage, {"sandbox", "--scene", "demo"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK(parse(storage, {"sandbox", "--scene", "objects", "--objects", "10"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK(parse(storage, {"sandbox", "--scene", "mesh", "--mesh", "a.gltf"}, options));
    }
}

TEST_CASE("sandbox upload budget is parsed (3-D1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--upload-bytes", "0"}, options));
    CHECK(options.uploadBytesPerFrame == 0);
    REQUIRE(parse(storage, {"sandbox", "--upload-bytes", "1048576"}, options));
    CHECK(options.uploadBytesPerFrame == 1048576);
    CHECK_FALSE(parse(storage, {"sandbox", "--upload-bytes", "-1"}, options));
    CHECK_FALSE(parse(storage, {"sandbox", "--upload-bytes", "abc"}, options));
}

TEST_CASE("sandbox report json requires benchmark (3-D2)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--report-json", "report.json"}, options));
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--benchmark", "--report-json", "report.json"}, options));
        CHECK(options.reportPath == "report.json");
    }
}

TEST_CASE("benchmarkFailed distinguishes success and failure (3-D2)") {
    nxt::engine::BenchmarkResult ok;
    CHECK_FALSE(nxt::sandbox::benchmarkFailed(ok));

    nxt::engine::BenchmarkResult closed;
    closed.windowClosed = true;
    CHECK(nxt::sandbox::benchmarkFailed(closed));

    nxt::engine::BenchmarkResult loadFailed;
    loadFailed.assetTotals.loadFailed = 1;
    CHECK(nxt::sandbox::benchmarkFailed(loadFailed));

    nxt::engine::BenchmarkResult meshFailed;
    meshFailed.assetTotals.meshFailed = 1;
    CHECK(nxt::sandbox::benchmarkFailed(meshFailed));

    nxt::engine::BenchmarkResult textureFailed;
    textureFailed.assetTotals.textureFailed = 1;
    CHECK(nxt::sandbox::benchmarkFailed(textureFailed));

    nxt::engine::BenchmarkResult datasetFailed;
    datasetFailed.assetTotals.datasetFailed = 1;
    CHECK(nxt::sandbox::benchmarkFailed(datasetFailed));
}

TEST_CASE("sandbox view mode is parsed (3-D3)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--view", "2d"}, options));
        CHECK(options.features.projectionMode == nxt::engine::ProjectionMode::Orthographic);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--view", "3d"}, options));
        CHECK(options.features.projectionMode == nxt::engine::ProjectionMode::Perspective);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--view", "iso"}, options));
    }
}

TEST_CASE("sandbox materials count is parsed (4-B4)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--benchmark", "--materials", "1"}, options));
        CHECK(options.materialCount == 1);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--materials", "8"}, options));
        CHECK(options.materialCount == 8);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "0"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "abc"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "8", "--mesh", "a.gltf"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "8", "--objects", "4"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "8", "--instances", "4"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "8", "--scene", "instances"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "8", "--scene", "shadow-fixture"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--materials", "8", "--stress"}, options));
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--materials", "8", "--scene", "demo"}, options));
        CHECK(options.materialCount == 8);
    }
}

TEST_CASE("sandbox 2d view rejects invalid combinations (3-D3)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--view", "2d", "--projection", "off"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--objects", "10", "--view", "2d"}, options));
    }
}

TEST_CASE("sandbox shadow options are parsed (4-C1)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow", "on"}, options));
        CHECK(options.features.shadow);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow", "off"}, options));
        CHECK_FALSE(options.features.shadow);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow-size", "1024"}, options));
        CHECK(options.features.shadowSize == 1024u);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow-size", "2048"}, options));
        CHECK(options.features.shadowSize == 2048u);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow-size", "4096"}, options));
        CHECK(options.features.shadowSize == 4096u);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--shadow", "maybe"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--shadow-size", "512"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--shadow-size", "0"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--shadow-size", "abc"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--objects", "10", "--shadow", "on"}, options));
    }
}

TEST_CASE("sandbox shadow pcf option is parsed (4-C2)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow", "on", "--shadow-pcf", "on"}, options));
        CHECK(options.features.shadow);
        CHECK(options.features.shadowPcf);
    }

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow", "on", "--shadow-pcf", "off"}, options));
        CHECK(options.features.shadow);
        CHECK_FALSE(options.features.shadowPcf);
    }

    // 기본값 확인 (--shadow-pcf 미지정 시 기본값 true)
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--shadow", "on"}, options));
        CHECK(options.features.shadow);
        CHECK(options.features.shadowPcf); // 기본 on
    }
}

TEST_CASE("sandbox shadow-fixture scene is parsed (4-C2)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--scene", "shadow-fixture", "--shadow", "on"}, options));
        CHECK(options.sceneKind == nxt::sandbox::SceneKind::ShadowFixture);
        CHECK(options.features.shadow);
    }
    {
        // shadow on/off 출력 차이를 비교할 수 있게 shadow off도 허용한다.
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--scene", "shadow-fixture", "--shadow", "off"}, options));
        CHECK(options.sceneKind == nxt::sandbox::SceneKind::ShadowFixture);
        CHECK_FALSE(options.features.shadow);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(
            parse(storage, {"sandbox", "--scene", "shadow-fixture", "--objects", "10", "--shadow", "on"}, options));
    }
}

TEST_CASE("sandbox instancing option is parsed (4-D1)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--instancing", "on"}, options));
        CHECK(options.features.instancing);
    }

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--instancing", "off"}, options));
        CHECK_FALSE(options.features.instancing);
    }

    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--instancing", "maybe"}, options));
    }
}

TEST_CASE("sandbox multidraw option is parsed (5-A3)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--multidraw", "on"}, options));
        CHECK(options.features.multiDraw);
    }

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--multidraw", "off"}, options));
        CHECK_FALSE(options.features.multiDraw);
    }

    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--multidraw", "maybe"}, options));
    }
}

TEST_CASE("sandbox bindless option is parsed (5-A4)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--bindless", "on"}, options));
        CHECK(options.features.bindless);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--bindless", "off"}, options));
        CHECK_FALSE(options.features.bindless);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--bindless", "maybe"}, options));
    }
}

TEST_CASE("sandbox queue role options are parsed (5-C1)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--async-compute", "on", "--transfer-queue", "on"}, options));
        CHECK(options.features.asyncCompute);
        CHECK(options.features.transferQueue);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--async-compute", "off", "--transfer-queue", "off"}, options));
        CHECK_FALSE(options.features.asyncCompute);
        CHECK_FALSE(options.features.transferQueue);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--async-compute", "maybe"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--transfer-queue", "maybe"}, options));
    }
}

TEST_CASE("sandbox instances world and count are parsed (4-D2)") {
    std::vector<std::string> storage;

    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--instances", "100000"}, options));
        CHECK(options.instancesSpecified);
        CHECK(options.instanceCount == 100000u);
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::Instances);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--scene", "instances"}, options));
        CHECK_FALSE(options.instancesSpecified);
        CHECK(options.instanceCount == nxt::sandbox::kDefaultObjectCount);
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::Instances);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--scene", "instances", "--instances", "4096"}, options));
        CHECK(options.instanceCount == 4096u);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--instances", "0"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--instances", "abc"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--instances", "10", "--objects", "10"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--instances", "10", "--mesh", "a.gltf"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--scene", "demo", "--instances", "10"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--scene", "mesh", "--instances", "10"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--instances", "10", "--stress"}, options));
    }
}

TEST_CASE("sandbox scene kind resolves selection and names (4-D2)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox"}, options));
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::Demo);
        CHECK(std::string(nxt::sandbox::sceneKindName(nxt::sandbox::SceneKind::Demo)) == "demo");
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--mesh", "a.gltf"}, options));
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::Mesh);
        CHECK(std::string(nxt::sandbox::sceneKindName(nxt::sandbox::SceneKind::Mesh)) == "mesh");
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--objects", "10"}, options));
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::Objects);
        CHECK(std::string(nxt::sandbox::sceneKindName(nxt::sandbox::SceneKind::Objects)) == "objects");
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--scene", "shadow-fixture"}, options));
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::ShadowFixture);
        CHECK(std::string(nxt::sandbox::sceneKindName(nxt::sandbox::SceneKind::ShadowFixture)) == "shadow-fixture");
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--scene", "instances"}, options));
        CHECK(nxt::sandbox::resolveSceneKind(options) == nxt::sandbox::SceneKind::Instances);
        CHECK(std::string(nxt::sandbox::sceneKindName(nxt::sandbox::SceneKind::Instances)) == "instances");
    }
}

TEST_CASE("sandbox clip world disables default shadow unless explicitly set (4-D2)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--objects", "1000"}, options));
        CHECK_FALSE(options.features.shadow);
        CHECK_FALSE(options.shadowSpecified);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--objects", "1000", "--shadow", "off"}, options));
        CHECK_FALSE(options.features.shadow);
        CHECK(options.shadowSpecified);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--objects", "1000", "--shadow", "on"}, options));
    }
}

TEST_CASE("sandbox indirect option is parsed (5-B2)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--indirect", "on"}, options));
        CHECK(options.features.indirect);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--indirect", "off"}, options));
        CHECK_FALSE(options.features.indirect);
    }
    nxt::sandbox::Options options;
    CHECK_FALSE(parse(storage, {"sandbox", "--indirect", "maybe"}, options));
}

TEST_CASE("sandbox gpu cull and indirect verify options are parsed (5-C4)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--gpu-cull", "on", "--indirect-verify", "on"}, options));
        CHECK(options.features.gpuCull);
        CHECK(options.features.indirectVerify);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--gpu-cull", "off", "--indirect-verify", "off"}, options));
        CHECK_FALSE(options.features.gpuCull);
        CHECK_FALSE(options.features.indirectVerify);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--gpu-cull", "maybe"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--indirect-verify", "maybe"}, options));
    }
}

TEST_CASE("sandbox multi indirect option is parsed (5-C5)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--multi-indirect", "on"}, options));
        CHECK(options.features.multiIndirect);
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--multi-indirect", "off"}, options));
        CHECK_FALSE(options.features.multiIndirect);
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--multi-indirect", "maybe"}, options));
    }
}

TEST_CASE("sandbox benchmark report json includes instance upload fields (4-D2)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--benchmark", "--scene", "instances", "--instances", "100000"}, options));

    nxt::engine::BenchmarkResult result;
    result.warmupFrames = 60;
    result.graphStats.batches = 7;
    result.graphStats.draws = 3;
    result.graphStats.subDraws = 100000;
    result.graphStats.vertices = 300000;
    result.graphStats.instances = 100000;
    result.graphStats.instancesPerDraw = 123.45;
    result.graphStats.instanceUploadBytes = 8'000'000;
    result.graphStats.instanceBufferCount = 2;
    result.graphStats.instanceBufferBytes = 20'971'520;
    result.graphStats.instanceAllocationCount = 2;
    result.graphStats.descriptorBinds = 11;
    result.graphStats.bindlessAllocations = 3;
    result.graphStats.bindlessReallocations = 0;
    result.graphStats.bindlessMemoryBytes = 33'408;
    result.graphStats.indirectDraws = 4;
    result.graphStats.indirectUploadBytes = 8'000'064;
    result.graphStats.indirectBufferCount = 2;
    result.graphStats.indirectBufferBytes = 20'971'520;
    result.graphStats.indirectAllocationCount = 2;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234abcdULL;
    info.actualWorkers = 4;
    info.meshCount = 1;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "nxt_sandbox_report_4d2_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"status\":\"ok\""));
    CHECK(json.find("\"scene\":\"instances\"") != std::string::npos);
    CHECK(json.find("\"instances\":100000") != std::string::npos);
    CHECK(json.find("\"warmup\":60") != std::string::npos);
    CHECK(json.find("\"draws\":3") != std::string::npos);
    CHECK(json.find("\"subDraws\":100000") != std::string::npos);
    CHECK(json.find("\"vertices\":300000") != std::string::npos);
    CHECK(json.find("\"instances\":100000") != std::string::npos);
    CHECK(json.find("\"multiDraw\":\"off\"") != std::string::npos);
    CHECK(json.find("\"indirect\":\"off\"") != std::string::npos);
    CHECK(json.find("\"multiIndirect\":\"off\"") != std::string::npos);
    CHECK(json.find("\"batches\":7") != std::string::npos);
    CHECK(json.find("\"instanceUploadBytes\":8000000") != std::string::npos);
    CHECK(json.find("\"instanceBuffers\":2") != std::string::npos);
    CHECK(json.find("\"instanceBufferBytes\":20971520") != std::string::npos);
    CHECK(json.find("\"instanceAllocations\":2") != std::string::npos);
    CHECK(json.find("\"descriptorBinds\":11") != std::string::npos);
    CHECK(json.find("\"bindlessAllocations\":3") != std::string::npos);
    CHECK(json.find("\"bindlessReallocations\":0") != std::string::npos);
    CHECK(json.find("\"bindlessMemoryBytes\":33408") != std::string::npos);
    CHECK(json.find("\"bindless\":\"on\"") != std::string::npos);
    CHECK(json.find("\"indirectDraws\":4") != std::string::npos);
    CHECK(json.find("\"indirectUploadBytes\":8000064") != std::string::npos);
    CHECK(json.find("\"indirectBuffers\":2") != std::string::npos);
    CHECK(json.find("\"indirectBufferBytes\":20971520") != std::string::npos);
    CHECK(json.find("\"indirectAllocations\":2") != std::string::npos);
    CHECK(json.ends_with("}\n"));
}

TEST_CASE("sandbox benchmark report json includes upload queue metrics (5-C2)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--benchmark", "--scene", "instances", "--instances", "16"}, options));

    nxt::engine::BenchmarkResult result;
    result.warmupFrames = 60;
    result.summary.frames = 10;
    result.summary.uploadCpuMs = 1.25;
    result.summary.uploadCpuP95Ms = 2.5;
    result.summary.uploadGpuMs = 3.0;
    result.summary.uploadGpuP95Ms = 4.0;
    result.summary.uploadTimed = true;
    result.graphStats.uploadQueueActive = true;
    result.graphStats.uploadBytes = 4096;
    result.graphStats.uploadCount = 2;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234abcdULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_5c2_upload_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.find("\"uploadCpuMs\":{\"p50\":1.250,\"p95\":2.500}") != std::string::npos);
    CHECK(json.find("\"uploadGpuMs\":{\"p50\":3.000,\"p95\":4.000,\"timed\":true}") != std::string::npos);
    CHECK(json.find("\"uploadQueueActive\":true") != std::string::npos);
    CHECK(json.find("\"uploadBytes\":4096") != std::string::npos);
    CHECK(json.find("\"uploadCount\":2") != std::string::npos);
}

TEST_CASE("sandbox benchmark report json includes compute metrics (5-C3)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--benchmark", "--scene", "demo"}, options));

    nxt::engine::BenchmarkResult result;
    result.summary.frames = 5;
    result.summary.computeCpuMs = 0.25;
    result.summary.computeCpuP95Ms = 0.5;
    result.summary.computeGpuMs = 0.125;
    result.summary.computeGpuP95Ms = 0.25;
    result.summary.computeTimed = true;
    result.summary.computeDispatches = 1;
    result.graphStats.computeQueueActive = true;
    result.graphStats.computeDispatches = 1;
    result.graphStats.particleMemoryBytes = 1572864;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x55aaULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_5c3_compute_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.find("\"computeCpuMs\":{\"p50\":0.250,\"p95\":0.500}") != std::string::npos);
    CHECK(json.find("\"computeMs\":{\"p50\":0.125,\"p95\":0.250,\"timed\":true}") != std::string::npos);
    CHECK(json.find("\"computeQueueActive\":true") != std::string::npos);
    CHECK(json.find("\"computeDispatches\":1") != std::string::npos);
    CHECK(json.find("\"particleMemoryBytes\":1572864") != std::string::npos);
    CHECK(json.find("\"compute\":\"on\"") != std::string::npos);
    CHECK(json.find("\"particles\":1024") != std::string::npos);
}

TEST_CASE("sandbox benchmark report json includes volumetric metrics (6-B4)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--benchmark", "--scene", "demo", "--volumetric", "on", "--ray-march-steps", "128",
                   "--volume-size", "64", "--tf", "blackbody"},
                  options));

    nxt::engine::BenchmarkResult result;
    result.summary.frames = 5;
    result.summary.volumetricGpuMs = 0.125;
    result.summary.volumetricGpuP95Ms = 0.25;
    result.summary.volumetricTimed = true;
    result.graphStats.volumeMemoryBytes = 4210688;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x77aaULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_6b4_volumetric_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.find("\"volumetricGpuMs\":{\"p50\":0.125,\"p95\":0.250,\"timed\":true}") != std::string::npos);
    CHECK(json.find("\"volumeMemoryBytes\":4210688") != std::string::npos);
    CHECK(json.find("\"volumetric\":\"on\"") != std::string::npos);
    CHECK(json.find("\"rayMarchSteps\":128") != std::string::npos);
    CHECK(json.find("\"volumeSize\":64") != std::string::npos);
    CHECK(json.find("\"transfer\":\"blackbody\"") != std::string::npos);
}

TEST_CASE("sandbox data options are parsed and validated (6-C1)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage,
                      {"sandbox", "--data", "on", "--data-path", "fixtures/dataset/scalar_4x3x2.csv"}, options));
        CHECK(options.features.data);
        CHECK(options.dataPath == "fixtures/dataset/scalar_4x3x2.csv");
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--data", "off"}, options));
        CHECK_FALSE(options.features.data);
        CHECK(options.dataPath.empty());
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--data", "on"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--data-path", "x.raw"}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--data", "on", "--data-path", ""}, options));
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--data", "maybe", "--data-path", "x.raw"}, options));
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--stress", "--data", "on", "--data-path", "x.raw"}, options));
        CHECK(options.stress);
        CHECK(options.features.data);
        CHECK(options.dataPath == "x.raw");
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--feature-report", "report.json", "--data", "on", "--data-path",
                                    "x.raw"},
                          options));
    }
}

TEST_CASE("sandbox benchmark report json includes dataset settings and counters (6-C1)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--benchmark", "--scene", "demo", "--data", "on", "--data-path",
                   "fixtures/dataset/scalar_4x3x2.csv"},
                  options));

    nxt::engine::BenchmarkResult result;
    result.assetTotals.datasetCompleted = 1;
    result.assetTotals.datasetFailed = 0;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234ULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_6c1_dataset_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"status\":\"ok\""));
    CHECK(json.find("\"data\":\"on\"") != std::string::npos);
    CHECK(json.find("\"dataPath\":\"fixtures/dataset/scalar_4x3x2.csv\"") != std::string::npos);
    CHECK(json.find("\"datasetCompleted\":1") != std::string::npos);
    CHECK(json.find("\"datasetFailed\":0") != std::string::npos);

    result.assetTotals.datasetFailed = 1;
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));
    std::ifstream failedInput(path, std::ios::binary);
    REQUIRE(failedInput.good());
    json.assign((std::istreambuf_iterator<char>(failedInput)), std::istreambuf_iterator<char>());
    failedInput.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"status\":\"asset-failed\""));
    CHECK(json.find("\"datasetFailed\":1") != std::string::npos);
}

TEST_CASE("sandbox benchmark report json includes dataset upload state and counters (6-C2)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--benchmark", "--scene", "demo", "--data", "on", "--data-path",
                   "fixtures/dataset/scalar_4x3x2.csv"},
                  options));

    nxt::engine::BenchmarkResult result;
    result.assetTotals.datasetCompleted = 1;
    result.assetTotals.datasetUploads = 1;
    result.assetTotals.datasetUploadBytes = 524288;
    result.assetTotals.uploads = 1;
    result.assetTotals.uploadBytes = 524288;
    result.dataset.id = nxt::assets::dataset::DatasetId{1};
    result.dataset.state = nxt::assets::dataset::DatasetState::Ready;
    result.dataset.stage = nxt::assets::dataset::DatasetStage::None;
    result.dataset.progressKnown = true;
    result.dataset.progress = 1.0f;
    result.dataset.readBytes = 168;
    result.dataset.totalBytes = 168;
    result.dataset.uploadedBytes = 524288;
    result.dataset.totalUploadBytes = 524288;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234ULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_6c2_dataset_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"status\":\"ok\""));
    CHECK(json.find("\"datasetUploads\":1") != std::string::npos);
    CHECK(json.find("\"datasetUploadBytes\":524288") != std::string::npos);
    CHECK(json.find("\"state\":\"ready\"") != std::string::npos);
    CHECK(json.find("\"error\":\"none\"") != std::string::npos);
    CHECK(json.find("\"progressKnown\":true") != std::string::npos);
    CHECK(json.find("\"progress\":1.000") != std::string::npos);
    CHECK(json.find("\"readBytes\":168") != std::string::npos);
    CHECK(json.find("\"uploadedBytes\":524288") != std::string::npos);
    CHECK(json.find("\"totalUploadBytes\":524288") != std::string::npos);

    result.dataset.state = nxt::assets::dataset::DatasetState::Failed;
    result.dataset.stage = nxt::assets::dataset::DatasetStage::Upload;
    result.dataset.error = nxt::assets::dataset::DatasetError{
        .code = nxt::assets::dataset::DatasetErrorCode::UploadFailed,
        .stage = nxt::assets::dataset::DatasetStage::Upload,
    };
    result.dataset.progress = 0.5f;
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));
    std::ifstream failedInput(path, std::ios::binary);
    REQUIRE(failedInput.good());
    json.assign((std::istreambuf_iterator<char>(failedInput)), std::istreambuf_iterator<char>());
    failedInput.close();
    std::filesystem::remove(path);

    CHECK(json.find("\"state\":\"failed\"") != std::string::npos);
    CHECK(json.find("\"error\":\"upload_failed\"") != std::string::npos);
    CHECK(json.find("\"stage\":\"upload\"") != std::string::npos);
    CHECK(json.find("\"progress\":0.500") != std::string::npos);
}

TEST_CASE("sandbox benchmark report json includes dataset timing and peak memory (6-C4)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--benchmark", "--scene", "demo", "--data", "on", "--data-path",
                   "fixtures/dataset/scalar_4x3x2.csv"},
                  options));

    nxt::engine::BenchmarkResult result;
    result.assetTotals.datasetCompleted = 1;
    result.assetTotals.datasetUploads = 1;
    result.assetTotals.datasetUploadBytes = 524288;
    result.assetTotals.uploadDeferred = 4;
    result.assetTotals.datasetUploadDeferred = 3;
    result.dataset.id = nxt::assets::dataset::DatasetId{1};
    result.dataset.state = nxt::assets::dataset::DatasetState::Ready;
    result.dataset.readBytes = 4096;
    result.dataset.totalBytes = 4096;
    result.dataset.uploadedBytes = 524288;
    result.dataset.totalUploadBytes = 524288;
    nxt::assets::dataset::DatasetMetadata metadata;
    metadata.format = nxt::assets::dataset::DatasetFormat::Raw3;
    metadata.scalarType = nxt::assets::dataset::DatasetScalarType::UInt8;
    metadata.dims = {16u, 16u, 16u};
    metadata.fileBytes = 4096;
    result.dataset.metadata = metadata;
    result.datasetTiming.requestLatencyNs = 250000;
    result.datasetTiming.requestToCpuReadyNs = 2500000;
    result.datasetTiming.requestToReadyNs = 5000000;
    result.datasetTiming.uploadNs = 2500000;
    result.datasetTiming.uploadCpuNs = 1500000;
    result.datasetTiming.uploadGpuNs = 800000;
    result.datasetTiming.uploadFrames = 4;
    result.peakDatasetCpuBytes = 65536;
    result.peakVolumeMemoryBytes = 528384;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234ULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_6c4_dataset_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"status\":\"ok\""));
    CHECK(json.find("\"datasetDeferred\":3") != std::string::npos);
    CHECK(json.find("\"format\":\"raw3\"") != std::string::npos);
    CHECK(json.find("\"scalarType\":\"uint8\"") != std::string::npos);
    CHECK(json.find("\"dimX\":16") != std::string::npos);
    CHECK(json.find("\"fileBytes\":4096") != std::string::npos);
    CHECK(json.find("\"requestLatencyMs\":0.250") != std::string::npos);
    CHECK(json.find("\"requestToCpuReadyMs\":2.500") != std::string::npos);
    CHECK(json.find("\"readyMs\":5.000") != std::string::npos);
    CHECK(json.find("\"uploadMs\":2.500") != std::string::npos);
    CHECK(json.find("\"uploadCpuMs\":1.500") != std::string::npos);
    CHECK(json.find("\"uploadGpuMs\":0.800") != std::string::npos);
    CHECK(json.find("\"uploadFrames\":4") != std::string::npos);
    CHECK(json.find("\"datasetCpuBytes\":65536") != std::string::npos);
    CHECK(json.find("\"volumeMemoryBytes\":528384") != std::string::npos);
}

TEST_CASE("sandbox data parameters are parsed through the neutral descriptor contract (6-C5)") {
    std::vector<std::string> storage;
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage,
                      {"sandbox", "--data-param", "nxt.volume.rayMarchSteps=128", "--data-param",
                       "nxt.volume.densityScale=2.5", "--data-param", "nxt.volume.clipping.enabled=on",
                       "--data-param", "nxt.volume.clipping.planeNormal=0,1,0"},
                      options));
        CHECK(options.features.rayMarchSteps == 128u);
        CHECK(options.rayMarchStepsSpecified);
        nxt::assets::dataset::DataParameterValue value{};
        REQUIRE(options.dataParameters.get(nxt::assets::dataset::DataParameterId::DensityScale, value).ok());
        CHECK(std::get<double>(value) == doctest::Approx(2.5));
        REQUIRE(options.dataParameters.get(nxt::assets::dataset::DataParameterId::ClippingEnabled, value).ok());
        CHECK(std::get<bool>(value));
    }
    {
        nxt::sandbox::Options options;
        REQUIRE(parse(storage, {"sandbox", "--data-param", "nxt.volume.rayMarchSteps=96"}, options));
        CHECK(options.features.rayMarchSteps == 96u);
        CHECK(options.dataParameters.value(nxt::assets::dataset::DataParameterId::RayMarchSteps) ==
              nxt::assets::dataset::DataParameterValue{std::int64_t{96}});
    }
    {
        nxt::sandbox::Options options;
        CHECK_FALSE(parse(storage, {"sandbox", "--data-param", "nxt.unknown=1"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--data-param", "nxt.volume.rayMarchSteps=4"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--data-param", "nxt.volume.rayMarchSteps"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--data-param", "nxt.data.normalization.min=2"}, options));
        CHECK_FALSE(parse(storage, {"sandbox", "--volumetric", "off", "--data-param",
                                    "nxt.volume.rayMarchSteps=128"},
                          options));
    }
}

TEST_CASE("sandbox benchmark report json includes data parameters and full dataset status (6-C5)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage, {"sandbox", "--benchmark", "--scene", "demo"}, options));

    nxt::engine::BenchmarkResult result;
    result.dataset.id = nxt::assets::dataset::DatasetId{7};
    result.dataset.generation = 3;
    result.dataset.state = nxt::assets::dataset::DatasetState::Failed;
    result.dataset.stage = nxt::assets::dataset::DatasetStage::Upload;
    result.dataset.error = nxt::assets::dataset::DatasetError{
        .code = nxt::assets::dataset::DatasetErrorCode::UploadFailed,
        .stage = nxt::assets::dataset::DatasetStage::Upload,
    };
    result.dataset.sourcePath = "fixtures/dataset/scalar_4x3x2.csv";
    result.dataset.totalBytes = 168;
    result.dataset.totalUploadBytes = 524288;
    result.dataset.uploadedBytes = 1024;
    result.assetTotals.datasetFailed = 1;
    REQUIRE(result.dataParameters.set(nxt::assets::dataset::DataParameterId::RayMarchSteps,
                                      std::int64_t{128})
                .ok());
    REQUIRE(result.dataParameters.set(nxt::assets::dataset::DataParameterId::ClippingEnabled, true).ok());

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234ULL;
    const nxt::renderer::Camera camera;
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_6c5_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.find("\"dataParameters\":{") != std::string::npos);
    CHECK(json.find("\"nxt.volume.rayMarchSteps\":128") != std::string::npos);
    CHECK(json.find("\"nxt.volume.clipping.enabled\":true") != std::string::npos);
    CHECK(json.find("\"sourcePath\":\"fixtures/dataset/scalar_4x3x2.csv\"") != std::string::npos);
    CHECK(json.find("\"id\":7") != std::string::npos);
    CHECK(json.find("\"generation\":3") != std::string::npos);
    CHECK(json.find("\"errorCategory\":\"upload\"") != std::string::npos);
    CHECK(json.find("\"messageKey\":\"upload_failed\"") != std::string::npos);
    CHECK(json.find("\"recoverable\":true") != std::string::npos);
}

TEST_CASE("sandbox benchmark report json includes transfer function model state (6-C3)") {
    std::vector<std::string> storage;
    nxt::sandbox::Options options;
    REQUIRE(parse(storage,
                  {"sandbox", "--benchmark", "--scene", "demo", "--volumetric", "on", "--tf", "bone",
                   "--tf-upload-bytes", "1024"},
                  options));

    nxt::engine::BenchmarkResult result;
    result.transferFunction = nxt::renderer::transferFunctionPresetModel(nxt::renderer::TransferFunctionPreset::Bone);
    result.transferFunctionHash = nxt::renderer::hashTransferFunctionPreset(nxt::renderer::TransferFunctionPreset::Bone);
    result.transferFunctionKey = "nxt.tf.bone";
    result.transferFunctionUploadPending = true;
    result.transferFunctionUploadedBytes = 1024;
    result.transferFunctionUploadTotalBytes = 4096;

    nxt::sandbox::BenchmarkReportInfo info;
    info.fixtureHash = 0x1234ULL;
    const nxt::renderer::Camera camera;

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "nxt_sandbox_report_6c3_tf_test.json";
    REQUIRE(nxt::sandbox::writeBenchmarkReportJson(path, options, result, info, camera));

    std::ifstream input(path, std::ios::binary);
    REQUIRE(input.good());
    std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    std::filesystem::remove(path);

    CHECK(json.starts_with("{\"status\":\"ok\""));
    CHECK(json.find("\"transfer\":\"bone\"") != std::string::npos);
    CHECK(json.find("\"tfUploadBytesPerFrame\":1024") != std::string::npos);
    CHECK(json.find("\"transferFunction\":{") != std::string::npos);
    CHECK(json.find("\"key\":\"nxt.tf.bone\"") != std::string::npos);
    CHECK(json.find("\"colormap\":\"grayscale\"") != std::string::npos);
    CHECK(json.find("\"lutWidth\":256") != std::string::npos);
    CHECK(json.find("\"gpuLutWidth\":256") != std::string::npos);
    CHECK(json.find("\"texelColor\":false") != std::string::npos);
    CHECK(json.find("\"uploadPending\":true") != std::string::npos);
    CHECK(json.find("\"uploadedBytes\":1024") != std::string::npos);
    CHECK(json.find("\"totalUploadBytes\":4096") != std::string::npos);
}
