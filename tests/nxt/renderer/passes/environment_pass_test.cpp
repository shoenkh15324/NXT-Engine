#include <doctest/doctest.h>
#include <nxt/renderer/passes/environment_pass.hpp>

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
}
