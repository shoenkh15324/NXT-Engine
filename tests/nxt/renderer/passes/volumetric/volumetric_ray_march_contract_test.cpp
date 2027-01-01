#include <doctest/doctest.h>
#include <nxt/renderer/passes/volumetric/volumetric_ray_march_pass.hpp>
#include <nxt/renderer/renderer_desc.hpp>
#include <nxt/renderer/texture/volume_texture.hpp>

TEST_CASE("volumetric ray march constants are the 6-B2 shader contract") {
    using namespace nxt::renderer;

    CHECK(kVolumetricRayMarchSet == 0u);
    CHECK(kVolumeRayMarchTextureBinding == 0u);

    CHECK(kDefaultRayMarchSteps == 64u);
    CHECK(kMinRayMarchSteps == 8u);
    CHECK(kMaxRayMarchSteps == 512u);
    CHECK(kDefaultRayMarchSteps >= kMinRayMarchSteps);
    CHECK(kDefaultRayMarchSteps <= kMaxRayMarchSteps);

    // 레이 마칭이 샘플링하는 볼륨은 6-B1 계약 그대로 RGBA32F이다.
    CHECK(VolumeTexture::format() == rhi::Format::R32G32B32A32Sfloat);

    // 볼륨 박스는 초기 볼륨 데이터가 담은 월드 공간 범위와 같다.
    CHECK(kVolumeWorldMin == doctest::Approx(-1.0f));
    CHECK(kVolumeWorldMax == doctest::Approx(1.0f));

    // 전송 함수 배율은 양수여야 화면에 볼륨이 보인다.
    CHECK(kVolumeTransferDensityScale > 0.0f);
    CHECK(kVolumeTransferOpacityScale > 0.0f);
    CHECK(kVolumeTransferColorScale > 0.0f);

    // 기능·패스 기술자의 기본값이 계약 상수와 일치한다.
    const RendererFeatureDesc features{};
    CHECK(features.volumetric);
    CHECK(features.rayMarchSteps == kDefaultRayMarchSteps);

    const VolumetricRayMarchPassDesc pass{};
    CHECK_FALSE(pass.enabled);
    CHECK(pass.colorFormat == rhi::Format::Undefined);
    CHECK(pass.depthFormat == rhi::Format::Undefined);
    CHECK(pass.vertexShader.empty());
    CHECK(pass.fragmentShader.empty());
    CHECK(pass.rayMarchSteps == kDefaultRayMarchSteps);
}
