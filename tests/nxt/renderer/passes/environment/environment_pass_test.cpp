#include <algorithm>
#include <doctest/doctest.h>
#include <nxt/assets/ibl/ibl_probe_data.hpp>
#include <nxt/renderer/ibl/ibl_probe.hpp>
#include <nxt/renderer/passes/environment/environment_pass.hpp>
#include <string_view>

namespace {

void checkVec3(const nxt::math::Vec3& value, float x, float y, float z) {
    CHECK(value.x == doctest::Approx(x));
    CHECK(value.y == doctest::Approx(y));
    CHECK(value.z == doctest::Approx(z));
}

} // namespace

TEST_CASE("환경 프리셋 하늘 색은 로드맵 값을 그대로 담는다 (4-A5)") {
    using nxt::renderer::EnvironmentPreset;
    const auto& dark = nxt::renderer::environmentColorsFor(EnvironmentPreset::Dark);
    checkVec3(dark.zenith, 0.02f, 0.03f, 0.08f);
    checkVec3(dark.horizon, 0.10f, 0.13f, 0.20f);
    checkVec3(dark.ground, 0.05f, 0.06f, 0.09f);

    const auto& neutral = nxt::renderer::environmentColorsFor(EnvironmentPreset::Neutral);
    checkVec3(neutral.zenith, 0.35f, 0.42f, 0.55f);
    checkVec3(neutral.horizon, 0.70f, 0.75f, 0.82f);
    checkVec3(neutral.ground, 0.45f, 0.47f, 0.50f);

    const auto& scientific = nxt::renderer::environmentColorsFor(EnvironmentPreset::Scientific);
    checkVec3(scientific.zenith, 0.10f, 0.30f, 0.70f);
    checkVec3(scientific.horizon, 0.85f, 0.90f, 0.95f);
    checkVec3(scientific.ground, 0.55f, 0.58f, 0.60f);

    // 축 색은 프리셋과 무관하다.
    checkVec3(neutral.axisX, dark.axisX.x, dark.axisX.y, dark.axisX.z);
    checkVec3(scientific.axisZ, dark.axisZ.x, dark.axisZ.y, dark.axisZ.z);

    CHECK(nxt::renderer::kSkyPushConstantSize == 128);
    CHECK(nxt::renderer::kGridPushConstantSize == 208);
    CHECK(std::string_view(nxt::renderer::skyboxModeName(nxt::renderer::SkyboxMode::Procedural)) == "procedural");
    CHECK(std::string_view(nxt::renderer::skyboxModeName(nxt::renderer::SkyboxMode::Cubemap)) == "cubemap");
    CHECK(std::string_view(nxt::renderer::skyboxModeName(nxt::renderer::SkyboxMode::Off)) == "off");
}

TEST_CASE("IBL 데이터 기본 해상도와 생성 결과가 고정 계약을 따른다 (5-D1)") {
    const nxt::assets::ibl::IblProbeSettings settings{};
    CHECK(settings.irradianceSize == 32u);
    CHECK(settings.prefilterSize == 128u);
    CHECK(settings.prefilterMipLevels == 5u);
    CHECK(settings.brdfLutSize == 512u);

    nxt::assets::ibl::IblProbeSettings small = settings;
    small.environmentSize = 8;
    small.irradianceSize = 4;
    small.prefilterSize = 8;
    small.prefilterMipLevels = 3;
    small.brdfLutSize = 8;
    small.irradianceSamples = 4;
    small.prefilterSamples = 4;
    small.brdfSamples = 4;
    const nxt::assets::ibl::IblProbeData data = nxt::assets::ibl::generateIblProbeData(small);
    CHECK(data.irradiance.size == 4u);
    CHECK(data.irradiance.mipLevels == 1u);
    CHECK(data.prefiltered.size == 8u);
    CHECK(data.prefiltered.mipLevels == 3u);
    CHECK(data.brdfLut.size == 8u);
    CHECK(data.irradiance.pixels.size() == 6u * 4u * 4u * 4u);
    CHECK(data.prefiltered.pixels.size() == 6u * (64u + 16u + 4u) * 4u);
    CHECK(data.brdfLut.pixels.size() == 8u * 8u * 2u);
    for (const float value : data.brdfLut.pixels) {
        CHECK(value >= 0.0f);
        CHECK(value <= 1.0f);
    }
    CHECK(data.cpuBytes() > 0u);

    // 5-D3: 절차적 환경 큐브맵에는 태양 성분이 없다. 하늘·지면 색만으로 1.0을 넘지 않는다.
    // 태양 스파이크(pow 256 * 4.0)가 돌아오면 이 검사가 실패한다.
    float maxEnvironment = 0.0f;
    for (const float value : data.environment.pixels) {
        maxEnvironment = std::max(maxEnvironment, value);
    }
    CHECK(maxEnvironment <= 1.0f);
}

TEST_CASE("HDR 중간 버퍼는 raw-copy 채널 스왑 대상이 아니다 (5-D4)") {
    using nxt::graphics::rhi::Format;
    CHECK(nxt::renderer::kHdrColorFormat == Format::R32G32B32A32Sfloat);
    CHECK_FALSE(nxt::renderer::needsChannelSwap(nxt::renderer::kHdrColorFormat, Format::B8G8R8A8Srgb));
    CHECK(nxt::renderer::needsChannelSwap(Format::R8G8B8A8Srgb, Format::B8G8R8A8Srgb));
    CHECK_FALSE(nxt::renderer::needsChannelSwap(Format::B8G8R8A8Srgb, Format::B8G8R8A8Srgb));
}

TEST_CASE("IBL pre-filtered 밉 수에서 시점 의존 반사 LOD 상한을 파생한다.") {
    // 기본 5밉(128~8)은 LOD 0~4를 쓴다. 셰이더의 roughness * maxLod 상한이 4.0이다.
    const nxt::assets::ibl::IblProbeSettings settings{};
    CHECK(nxt::renderer::iblMaxPrefilterLod(settings.prefilterMipLevels) == doctest::Approx(4.0f));

    CHECK(nxt::renderer::iblMaxPrefilterLod(5u) == doctest::Approx(4.0f));
    CHECK(nxt::renderer::iblMaxPrefilterLod(3u) == doctest::Approx(2.0f));
    CHECK(nxt::renderer::iblMaxPrefilterLod(2u) == doctest::Approx(1.0f));
    // --ibl off의 1밉 zero cubemap과 0밉 클램프는 LOD 0만 쓴다.
    CHECK(nxt::renderer::iblMaxPrefilterLod(1u) == doctest::Approx(0.0f));
    CHECK(nxt::renderer::iblMaxPrefilterLod(0u) == doctest::Approx(0.0f));
}
