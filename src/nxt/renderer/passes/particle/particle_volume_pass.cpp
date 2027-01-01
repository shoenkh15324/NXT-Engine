#include <array>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/jobs/parallel.hpp>
#include <nxt/renderer/passes/particle/particle_volume_pass.hpp>
#include <span>
#include <utility>

namespace nxt::renderer {

namespace jobs = ::nxt::core::jobs;

ParticleState initialParticleState(std::uint32_t index) noexcept {
    const auto unit = [](std::uint32_t value, std::uint32_t divisor) noexcept {
        return static_cast<float>(value) / static_cast<float>(divisor);
    };

    // 삼각함수 없이 정수 모듈로와 나눗셈만 사용해 초기 상태를 닫힌 식으로 만든다.
    const float px = (unit(index % 17u, 16u) * 2.0f) - 1.0f;
    const float py = (unit(index % 13u, 12u) * 2.0f) - 1.0f;
    const float pz = (unit(index % 11u, 10u) * 2.0f) - 1.0f;

    const float vx = ((unit((index * 3u) % 7u, 6u) * 2.0f) - 1.0f) * 0.25f;
    const float vy = ((unit((index * 5u) % 7u, 6u) * 2.0f) - 1.0f) * 0.25f;
    const float vz = ((unit((index * 2u) % 7u, 6u) * 2.0f) - 1.0f) * 0.25f;

    return ParticleState{
        .position = std::array<float, 4>{px, py, pz, 1.0f},
        .velocity = std::array<float, 4>{vx, vy, vz, 0.0f},
    };
}

ParticleVolumePass::ParticleVolumePass(const rhi::Device& device, ::nxt::core::jobs::Scheduler& scheduler, bool enabled,
                                       std::uint32_t capacity, std::span<const std::uint32_t> particleShader,
                                       std::span<const std::uint32_t> volumeShader)
    : device_(device) {
    if (!enabled) {
        return;
    }
    if (capacity == 0u) {
        NXT_LOG_WARN(Renderer, Passes, "particle capacity must be positive; pass disabled");
        return;
    }
    if (particleShader.empty() || volumeShader.empty()) {
        NXT_LOG_WARN(Renderer, Passes, "particle/volume compute shaders are unavailable; pass disabled");
        return;
    }

    capacity_ = capacity;
    particleShader_ = rhi::createShader(device_, particleShader);
    volumeShader_ = rhi::createShader(device_, volumeShader);
    createBuffers();
    createDensityImage();
    createDescriptors();
    createPipelines();
    initializeParticles(scheduler);
    initializeDensity();
    enabled_ = true;

    NXT_LOG_INFO(Renderer, Passes,
                 "particle volume pass created: particles={} volume={}x{} slots={} chain=previousSlot "
                 "workgroups={}/{}x{} dispatches={}",
                 capacity_, kVolumeDensityWidth, kVolumeDensityHeight, kParticleVolumeSlots,
                 kParticleUpdateWorkgroupSize, kVolumeUpdateWorkgroupWidth, kVolumeUpdateWorkgroupHeight,
                 kParticleVolumeDispatchCount);
}

ParticleVolumePass::~ParticleVolumePass() {
    destroy();
}

void ParticleVolumePass::createBuffers() {
    const std::uint64_t bytes = static_cast<std::uint64_t>(capacity_) * 4u * sizeof(float);
    const rhi::BufferDesc desc{
        .size = bytes,
        .usage = rhi::BufferUsage::Storage,
        .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
    };

    for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
        positionBuffers_[slot] = rhi::createBuffer(device_, desc);
        velocityBuffers_[slot] = rhi::createBuffer(device_, desc);
        positionMapped_[slot] =
            rhi::mapMemory(device_, positionBuffers_[slot].memory, 0, static_cast<std::size_t>(bytes));
        velocityMapped_[slot] =
            rhi::mapMemory(device_, velocityBuffers_[slot].memory, 0, static_cast<std::size_t>(bytes));
    }
}

void ParticleVolumePass::createDensityImage() {
    for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
        densityAllocations_[slot] =
            rhi::createImage(device_, rhi::ImageDesc{
                                          .extent = {.width = kVolumeDensityWidth, .height = kVolumeDensityHeight},
                                          .format = densityFormat(),
                                          .usage = rhi::ImageUsage::Storage | rhi::ImageUsage::Sampled,
                                          .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                          .mipLevels = 1,
                                      });
        densityViews_[slot] = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                                .image = densityAllocations_[slot].image,
                                                                .format = densityFormat(),
                                                                .baseMipLevel = 0,
                                                                .mipLevelCount = 1,
                                                            });
    }
}

void ParticleVolumePass::createDescriptors() {
    const std::array<rhi::DescriptorBinding, 5> bindings{{
        {.binding = kParticlePositionBinding,
         .type = rhi::DescriptorType::StorageBuffer,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
        {.binding = kParticleVelocityBinding,
         .type = rhi::DescriptorType::StorageBuffer,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
        {.binding = kVolumeDensityBinding,
         .type = rhi::DescriptorType::StorageImage,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
        {.binding = kParticlePreviousPositionBinding,
         .type = rhi::DescriptorType::StorageBuffer,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
        {.binding = kParticlePreviousVelocityBinding,
         .type = rhi::DescriptorType::StorageBuffer,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
    }};
    setLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    pool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = static_cast<std::uint32_t>(kParticleVolumeSlots),
                                         .storageBuffers = static_cast<std::uint32_t>(kParticleVolumeSlots * 4u),
                                         .storageImages = static_cast<std::uint32_t>(kParticleVolumeSlots)});

    const std::uint64_t bytes = static_cast<std::uint64_t>(capacity_) * 4u * sizeof(float);
    for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
        // 6-A3: 현재 슬롯(binding 0/1)은 이번 배치의 쓰기 대상이고, 이전 슬롯
        // (binding 3/4)은 갱신이 이어받는 읽기 대상이다. 링이라 slot 0의 이전은 slot 15다.
        const std::size_t previous = (slot + kParticleVolumeSlots - 1u) % kParticleVolumeSlots;
        sets_[slot] = rhi::allocateDescriptorSet(device_, pool_, setLayout_);
        rhi::updateStorageBuffer(device_, sets_[slot], kParticlePositionBinding, positionBuffers_[slot].buffer, 0,
                                 bytes);
        rhi::updateStorageBuffer(device_, sets_[slot], kParticleVelocityBinding, velocityBuffers_[slot].buffer, 0,
                                 bytes);
        rhi::updateStorageImage(device_, sets_[slot], kVolumeDensityBinding, densityViews_[slot]);
        rhi::updateStorageBuffer(device_, sets_[slot], kParticlePreviousPositionBinding,
                                 positionBuffers_[previous].buffer, 0, bytes);
        rhi::updateStorageBuffer(device_, sets_[slot], kParticlePreviousVelocityBinding,
                                 velocityBuffers_[previous].buffer, 0, bytes);
    }
}

void ParticleVolumePass::createPipelines() {
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{setLayout_};

    const std::array<rhi::PushConstantRange, 1> particleRanges{{
        rhi::PushConstantRange{
            .stage = rhi::ShaderStage::Compute,
            .offset = 0u,
            .size = static_cast<std::uint32_t>(sizeof(ParticlePushConstants)),
        },
    }};
    particlePipeline_ = rhi::createComputePipeline(device_, rhi::ComputePipelineDesc{
                                                                .computeShader = particleShader_,
                                                                .pushConstants = particleRanges,
                                                                .descriptorSetLayouts = setLayouts,
                                                            });

    const std::array<rhi::PushConstantRange, 1> volumeRanges{{
        rhi::PushConstantRange{
            .stage = rhi::ShaderStage::Compute,
            .offset = 0u,
            .size = static_cast<std::uint32_t>(sizeof(VolumePushConstants)),
        },
    }};
    volumePipeline_ = rhi::createComputePipeline(device_, rhi::ComputePipelineDesc{
                                                              .computeShader = volumeShader_,
                                                              .pushConstants = volumeRanges,
                                                              .descriptorSetLayouts = setLayouts,
                                                          });
}

void ParticleVolumePass::initializeParticles(::nxt::core::jobs::Scheduler& scheduler) {
    const std::size_t total = kParticleVolumeSlots * static_cast<std::size_t>(capacity_);
    jobs::parallelFor(scheduler, 0, total, [this](std::size_t, std::size_t begin, std::size_t end) {
        for (std::size_t item = begin; item < end; ++item) {
            const std::size_t slot = item / static_cast<std::size_t>(capacity_);
            const std::uint32_t index = static_cast<std::uint32_t>(item % static_cast<std::size_t>(capacity_));
            const ParticleState state = initialParticleState(index);

            auto* positions = static_cast<float*>(positionMapped_[slot]);
            auto* velocities = static_cast<float*>(velocityMapped_[slot]);
            std::memcpy(positions + (static_cast<std::size_t>(index) * 4u), state.position.data(),
                        sizeof(state.position));
            std::memcpy(velocities + (static_cast<std::size_t>(index) * 4u), state.velocity.data(),
                        sizeof(state.velocity));
        }
    });
}

void ParticleVolumePass::initializeDensity() {
    // 첫 프레임 전에 모든 슬롯의 볼륨 이미지를 한 번 기록하고 ShaderReadOnlyOptimal로
    // 돌려놓는다. 그래야 매 프레임 그래프가 initialUsage=Sampled 전체를 유지할 수 있다.
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_);
    const rhi::Fence fence = rhi::createFence(device_);
    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);
        for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
            encoder->imageBarrier(densityAllocations_[slot].image,
                                  rhi::ImageBarrier{
                                      .oldLayout = rhi::ImageLayout::Undefined,
                                      .newLayout = rhi::ImageLayout::General,
                                      .sourceStage = rhi::PipelineStage::TopOfPipe,
                                      .sourceAccess = rhi::Access::None,
                                      .destinationStage = rhi::PipelineStage::ComputeShader,
                                      .destinationAccess = rhi::Access::ShaderWrite,
                                  });
            recordVolumeUpdate(*encoder, static_cast<std::uint32_t>(slot));
            encoder->imageBarrier(densityAllocations_[slot].image,
                                  rhi::ImageBarrier{
                                      .oldLayout = rhi::ImageLayout::General,
                                      .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                      .sourceStage = rhi::PipelineStage::ComputeShader,
                                      .sourceAccess = rhi::Access::ShaderWrite,
                                      .destinationStage = rhi::PipelineStage::FragmentShader,
                                      .destinationAccess = rhi::Access::ShaderRead,
                                  });
        }
    }
    rhi::endCommandBuffer(device_, commandBuffer);
    rhi::resetFence(device_, fence);
    rhi::submit(device_, commandBuffer, fence);
    rhi::waitFence(device_, fence);
    rhi::destroyFence(device_, fence);
    rhi::destroyCommandBuffer(device_, commandBuffer);
}

void ParticleVolumePass::recordPreviousStateBarrier(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const {
    // 6-A3: 이전 프레임 compute 배치가 쓴 입자 상태를 이번 배치의 디스패치가
    // 읽는다. 배치는 모두 같은 큐에 제출되어 실행 순서가 보장되고, 이 배리어가
    // 직전 쓰기의 메모리 가시성을 명시한다.
    const std::size_t previousSlot = previousSlotForFrame(frameNumber);
    const rhi::BufferBarrier barrier{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::ComputeShader,
        .destinationAccess = rhi::Access::ShaderRead,
    };
    encoder.bufferBarrier(positionBuffers_[previousSlot].buffer, barrier);
    encoder.bufferBarrier(velocityBuffers_[previousSlot].buffer, barrier);
}

void ParticleVolumePass::recordParticleUpdate(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const {
    const std::size_t slot = slotForFrame(frameNumber);
    const ParticlePushConstants constants{
        .deltaTime = kParticleFixedDeltaSeconds,
        .count = capacity_,
        .frameIndex = static_cast<std::uint32_t>(frameNumber),
        .reserved = 0u,
    };
    encoder.setComputePipeline(particlePipeline_);
    encoder.bindDescriptorSet(sets_[slot], kParticleUpdateSet);
    encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
    encoder.dispatch(particleUpdateGroupCount(capacity_), 1u, 1u);
}

void ParticleVolumePass::recordVolumeUpdate(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const {
    const std::size_t slot = slotForFrame(frameNumber);
    const VolumePushConstants constants{
        .width = kVolumeDensityWidth,
        .height = kVolumeDensityHeight,
        .frameIndex = static_cast<std::uint32_t>(frameNumber),
        .deltaTime = kParticleFixedDeltaSeconds,
    };
    encoder.setComputePipeline(volumePipeline_);
    encoder.bindDescriptorSet(sets_[slot], kParticleUpdateSet);
    encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
    encoder.dispatch(volumeUpdateGroupCountX(kVolumeDensityWidth), volumeUpdateGroupCountY(kVolumeDensityHeight), 1u);
}

std::size_t ParticleVolumePass::declare(RenderGraph& graph, ResourceRef density, PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "particleVolumeUpdate",
        .reads = {},
        .writes = {ResourceAccess{.resource = density, .usage = ResourceUsage::StorageWrite}},
        .callback = std::move(callback),
        .domain = PassDomain::Compute,
    });
}

void ParticleVolumePass::record(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const {
    if (!enabled_) {
        return;
    }
    recordPreviousStateBarrier(encoder, frameNumber);
    recordParticleUpdate(encoder, frameNumber);
    recordVolumeUpdate(encoder, frameNumber);
}

void ParticleVolumePass::recordBarrier(rhi::CommandEncoder& encoder, std::uint64_t frameNumber) const {
    if (!enabled_) {
        return;
    }
    const std::size_t slot = slotForFrame(frameNumber);
    const rhi::BufferBarrier barrier{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::VertexShader,
        .destinationAccess = rhi::Access::ShaderRead,
    };
    encoder.bufferBarrier(positionBuffers_[slot].buffer, barrier);
}

void ParticleVolumePass::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

    if (particlePipeline_.valid()) {
        rhi::destroyComputePipeline(device_, particlePipeline_);
        particlePipeline_ = {};
    }
    if (volumePipeline_.valid()) {
        rhi::destroyComputePipeline(device_, volumePipeline_);
        volumePipeline_ = {};
    }
    if (pool_.valid()) {
        for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
            if (sets_[slot].valid()) {
                rhi::freeDescriptorSet(device_, pool_, sets_[slot]);
                sets_[slot] = {};
            }
        }
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (setLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, setLayout_);
        setLayout_ = {};
    }
    for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
        if (densityViews_[slot].valid()) {
            rhi::destroyImageView(device_, densityViews_[slot]);
            densityViews_[slot] = {};
        }
        if (densityAllocations_[slot].image.valid()) {
            rhi::destroyImage(device_, densityAllocations_[slot]);
            densityAllocations_[slot] = {};
        }
    }
    for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
        if (positionMapped_[slot] != nullptr) {
            rhi::unmapMemory(device_, positionBuffers_[slot].memory);
            positionMapped_[slot] = nullptr;
        }
        if (velocityMapped_[slot] != nullptr) {
            rhi::unmapMemory(device_, velocityBuffers_[slot].memory);
            velocityMapped_[slot] = nullptr;
        }
        if (positionBuffers_[slot].buffer.valid()) {
            rhi::destroyBuffer(device_, positionBuffers_[slot]);
            positionBuffers_[slot] = {};
        }
        if (velocityBuffers_[slot].buffer.valid()) {
            rhi::destroyBuffer(device_, velocityBuffers_[slot]);
            velocityBuffers_[slot] = {};
        }
    }
    if (particleShader_.valid()) {
        rhi::destroyShader(device_, particleShader_);
        particleShader_ = {};
    }
    if (volumeShader_.valid()) {
        rhi::destroyShader(device_, volumeShader_);
        volumeShader_ = {};
    }
    enabled_ = false;
}

} // namespace nxt::renderer
