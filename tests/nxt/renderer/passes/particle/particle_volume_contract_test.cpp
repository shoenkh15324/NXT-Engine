#include <doctest/doctest.h>
#include <nxt/renderer/passes/particle/particle_volume_pass.hpp>
#include <nxt/renderer/passes/particle/particle_volume_render_pass.hpp>
#include <nxt/renderer/renderer_desc.hpp>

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
    CHECK(kParticleRenderVerticesPerParticle == 6u);
    CHECK(kParticleRenderPointPixels == doctest::Approx(3.5f));
}

TEST_CASE("particle update chains the previous frame slot (6-A3)") {
    using namespace nxt::renderer;

    CHECK(kParticlePreviousPositionBinding == 3u);
    CHECK(kParticlePreviousVelocityBinding == 4u);
    CHECK(kParticlePreviousPositionBinding != kParticlePositionBinding);
    CHECK(kParticlePreviousVelocityBinding != kParticleVelocityBinding);

    CHECK(ParticleVolumePass::previousSlotForFrame(0u) == kParticleVolumeSlots - 1u);
    CHECK(ParticleVolumePass::previousSlotForFrame(1u) == 0u);
    CHECK(ParticleVolumePass::previousSlotForFrame(16u) == kParticleVolumeSlots - 1u);
    CHECK(ParticleVolumePass::previousSlotForFrame(17u) == 0u);

    // 모노토닉 프레임 번호는 레인 인덱스(0..3)처럼 4마다 되돌아가지 않고 링 전체를 돈다.
    CHECK(ParticleVolumePass::slotForFrame(4u) == 4u);
    CHECK(ParticleVolumePass::previousSlotForFrame(4u) == 3u);

    // 어떤 프레임에서든 이전 슬롯은 자기 슬롯과 다르고 정확히 한 칸 뒤다.
    for (std::uint32_t frame = 0; frame < 64u; ++frame) {
        const std::size_t current = ParticleVolumePass::slotForFrame(frame);
        const std::size_t previous = ParticleVolumePass::previousSlotForFrame(frame);
        CHECK(previous != current);
        CHECK(((previous + 1u) % kParticleVolumeSlots) == current);
    }
}

TEST_CASE("particle capacity defaults and memory estimate follow the 6-A4 contract") {
    using namespace nxt::renderer;

    CHECK(RendererFeatureDesc{}.particleCount == kParticleCapacity);

    // 슬롯당 위치·속도 버퍼 2개(capacity x 16B)와 16슬롯 64x64 RGBA32F 밀도 이미지(1,048,576B)
    const std::uint64_t densityBytes = kParticleVolumeSlots * kVolumeDensityWidth * kVolumeDensityHeight * 4u * 4u;
    CHECK(densityBytes == 1048576u);
    CHECK(ParticleVolumePass::memoryBytesFor(kParticleCapacity) == 1572864u);
    CHECK(ParticleVolumePass::memoryBytesFor(kParticleCapacity * 16u) ==
          densityBytes + (kParticleCapacity * 16u * 16u * 32u));
}
