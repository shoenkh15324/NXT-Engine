#include <doctest/doctest.h>
#include <nxt/renderer/passes/particle_volume_pass.hpp>
#include <nxt/renderer/passes/particle_volume_render_pass.hpp>

TEST_CASE("particle and volume update constants are the 6-A1 shader contract") {
    using namespace nxt::renderer;

    CHECK(kParticleUpdateSet == 0u);
    CHECK(kParticlePositionBinding == 0u);
    CHECK(kParticleVelocityBinding == 1u);
    CHECK(kVolumeDensityBinding == 2u);

    CHECK(kParticleUpdateWorkgroupSize == 64u);
    CHECK(kVolumeUpdateWorkgroupWidth == 8u);
    CHECK(kVolumeUpdateWorkgroupHeight == 8u);

    CHECK(kParticleCapacity == 1024u);
    CHECK(kVolumeDensityWidth == 64u);
    CHECK(kVolumeDensityHeight == 64u);
    CHECK(kParticleVolumeDispatchCount == 2u);
    CHECK(kParticleFixedDeltaSeconds == doctest::Approx(1.0f / 60.0f));

    CHECK(particleUpdateGroupCount(kParticleCapacity) == 16u);
    CHECK(particleUpdateGroupCount(kParticleCapacity + 1u) == 17u);
    CHECK(particleUpdateGroupCount(0u) == 0u);

    CHECK(volumeUpdateGroupCountX(kVolumeDensityWidth) == 8u);
    CHECK(volumeUpdateGroupCountY(kVolumeDensityHeight) == 8u);
    CHECK(volumeUpdateGroupCountX(kVolumeDensityWidth + 1u) == 9u);
    CHECK(volumeUpdateGroupCountY(kVolumeDensityHeight + 1u) == 9u);
    CHECK(volumeUpdateGroupCountX(0u) == 0u);
    CHECK(volumeUpdateGroupCountY(0u) == 0u);
}

TEST_CASE("particle initial state is closed-form deterministic (6-A1)") {
    using namespace nxt::renderer;

    const ParticleState first = initialParticleState(0u);
    const ParticleState again = initialParticleState(0u);
    for (std::size_t component = 0; component < 4u; ++component) {
        CHECK(first.position[component] == again.position[component]);
        CHECK(first.velocity[component] == again.velocity[component]);
    }

    CHECK(first.position[0] == doctest::Approx(-1.0f));
    CHECK(first.position[1] == doctest::Approx(-1.0f));
    CHECK(first.position[2] == doctest::Approx(-1.0f));
    CHECK(first.position[3] == doctest::Approx(1.0f));
    CHECK(first.velocity[0] == doctest::Approx(-0.25f));
    CHECK(first.velocity[1] == doctest::Approx(-0.25f));
    CHECK(first.velocity[2] == doctest::Approx(-0.25f));
    CHECK(first.velocity[3] == doctest::Approx(0.0f));

    bool allInRange = true;
    for (std::uint32_t index = 0; index < kParticleCapacity; ++index) {
        const ParticleState state = initialParticleState(index);
        for (std::size_t axis = 0; axis < 3u; ++axis) {
            allInRange = allInRange && (state.position[axis] >= -1.0f) && (state.position[axis] <= 1.0f);
            allInRange = allInRange && (state.velocity[axis] >= -0.25f) && (state.velocity[axis] <= 0.25f);
        }
    }
    CHECK(allInRange);
}

TEST_CASE("particle and volume slots rotate across in-flight frames (6-A2)") {
    using namespace nxt::renderer;

    CHECK(kParticleVolumeSlots == kFrameUniformSlots);
    CHECK(kParticleVolumeSlots == 16u);
    CHECK(ParticleVolumePass::slotForFrame(0u) == 0u);
    CHECK(ParticleVolumePass::slotForFrame(15u) == 15u);
    CHECK(ParticleVolumePass::slotForFrame(16u) == 0u);
    CHECK(ParticleVolumePass::slotForFrame(17u) == 1u);
    CHECK(ParticleVolumePass::slotForFrame(31u) == 15u);
}

TEST_CASE("particle volume render pass consume bindings follow the 6-A2 graphics contract") {
    using namespace nxt::renderer;

    CHECK(kParticleVolumeRenderSet == 0u);
    CHECK(kParticleRenderPositionBinding == 0u);
    CHECK(kParticleRenderDensityBinding == 1u);
    CHECK(kParticleRenderPositionBinding == kParticlePositionBinding);
    CHECK(kParticleRenderDensityBinding != kVolumeDensityBinding);
}
