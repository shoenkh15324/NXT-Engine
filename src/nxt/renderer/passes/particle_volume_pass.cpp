#include <array>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/particle_volume_pass.hpp>
#include <span>
#include <utility>

namespace nxt::renderer {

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

ParticleVolumePass::ParticleVolumePass(const rhi::Device& device, bool enabled,
                                       std::span<const std::uint32_t> particleShader,
                                       std::span<const std::uint32_t> volumeShader)
    : device_(device) {
    if (!enabled) {
        return;
    }
    if (particleShader.empty() || volumeShader.empty()) {
        NXT_LOG_WARN(Renderer, Passes, "particle/volume compute shaders are unavailable; pass disabled");
        return;
    }

    particleShader_ = rhi::createShader(device_, particleShader);
    volumeShader_ = rhi::createShader(device_, volumeShader);
    createBuffers();
    createDensityImage();
    createDescriptors();
    createPipelines();
    initializeParticles();
    initializeDensity();
    enabled_ = true;

    NXT_LOG_INFO(Renderer, Passes,
                 "particle volume pass created: particles={} volume={}x{} workgroups={}/{}x{} dispatches={}",
                 kParticleCapacity, kVolumeDensityWidth, kVolumeDensityHeight, kParticleUpdateWorkgroupSize,
                 kVolumeUpdateWorkgroupWidth, kVolumeUpdateWorkgroupHeight, kParticleVolumeDispatchCount);
}

ParticleVolumePass::~ParticleVolumePass() {
    destroy();
}

void ParticleVolumePass::createBuffers() {
    const std::uint64_t bytes = static_cast<std::uint64_t>(kParticleCapacity) * 4u * sizeof(float);
    const rhi::BufferDesc desc{
        .size = bytes,
        .usage = rhi::BufferUsage::Storage,
        .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
    };
    positionBuffer_ = rhi::createBuffer(device_, desc);
    velocityBuffer_ = rhi::createBuffer(device_, desc);
    positionMapped_ = rhi::mapMemory(device_, positionBuffer_.memory, 0, static_cast<size_t>(bytes));
    velocityMapped_ = rhi::mapMemory(device_, velocityBuffer_.memory, 0, static_cast<std::size_t>(bytes));
}

void ParticleVolumePass::createDensityImage() {
    densityAllocation_ =
        rhi::createImage(device_, rhi::ImageDesc{
                                      .extent = {.width = kVolumeDensityWidth, .height = kVolumeDensityHeight},
                                      .format = densityFormat(),
                                      .usage = rhi::ImageUsage::Storage | rhi::ImageUsage::Sampled,
                                      .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                      .mipLevels = 1,
                                  });
    densityView_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                     .image = densityAllocation_.image,
                                                     .format = densityFormat(),
                                                     .baseMipLevel = 0,
                                                     .mipLevelCount = 1,
                                                 });
}

void ParticleVolumePass::createDescriptors() {
    const std::array<rhi::DescriptorBinding, 3> bindings{{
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
    }};
    setLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    pool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = 1u, .storageBuffers = 2u, .storageImages = 1u});
    set_ = rhi::allocateDescriptorSet(device_, pool_, setLayout_);

    const std::uint64_t bytes = static_cast<std::uint64_t>(kParticleCapacity) * 4u * sizeof(float);
    rhi::updateStorageBuffer(device_, set_, kParticlePositionBinding, positionBuffer_.buffer, 0, bytes);
    rhi::updateStorageBuffer(device_, set_, kParticleVelocityBinding, velocityBuffer_.buffer, 0, bytes);
    rhi::updateStorageImage(device_, set_, kVolumeDensityBinding, densityView_);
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

void ParticleVolumePass::initializeParticles() {
    auto* positions = static_cast<float*>(positionMapped_);
    auto* velocities = static_cast<float*>(velocityMapped_);
    for (std::uint32_t index = 0; index < kParticleCapacity; ++index) {
        const ParticleState state = initialParticleState(index);
        std::memcpy(positions + (static_cast<std::size_t>(index) * 4u), state.position.data(), sizeof(state.position));
        std::memcpy(velocities + (static_cast<std::size_t>(index) * 4u), state.velocity.data(), sizeof(state.velocity));
    }
}

void ParticleVolumePass::initializeDensity() {
    // 첫 프레임 전에 볼륨 이미지를 한 번 기록하고 ShaderReadOnlyOptimal로 돌려놓는다.
    // 그래야 매 프레임 그래프가 initialUsage=Sampled 전체를 유지할 수 있다.
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_);
    const rhi::Fence fence = rhi::createFence(device_);
    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);
        encoder->imageBarrier(densityAllocation_.image, rhi::ImageBarrier{
                                                            .oldLayout = rhi::ImageLayout::Undefined,
                                                            .newLayout = rhi::ImageLayout::General,
                                                            .sourceStage = rhi::PipelineStage::TopOfPipe,
                                                            .sourceAccess = rhi::Access::None,
                                                            .destinationStage = rhi::PipelineStage::ComputeShader,
                                                            .destinationAccess = rhi::Access::ShaderWrite,
                                                        });
        recordVolumeUpdate(*encoder, 0u);
        encoder->imageBarrier(densityAllocation_.image, rhi::ImageBarrier{
                                                            .oldLayout = rhi::ImageLayout::General,
                                                            .newLayout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                                                            .sourceStage = rhi::PipelineStage::ComputeShader,
                                                            .sourceAccess = rhi::Access::ShaderWrite,
                                                            .destinationStage = rhi::PipelineStage::FragmentShader,
                                                            .destinationAccess = rhi::Access::ShaderRead,
                                                        });
    }
    rhi::endCommandBuffer(device_, commandBuffer);
    rhi::resetFence(device_, fence);
    rhi::submit(device_, commandBuffer, fence);
    rhi::waitFence(device_, fence);
    rhi::destroyFence(device_, fence);
    rhi::destroyCommandBuffer(device_, commandBuffer);
}

void ParticleVolumePass::recordParticleUpdate(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const {
    const ParticlePushConstants constants{
        .deltaTime = kParticleFixedDeltaSeconds,
        .count = kParticleCapacity,
        .frameIndex = frameIndex,
        .reserved = 0u,
    };
    encoder.setComputePipeline(particlePipeline_);
    encoder.bindDescriptorSet(set_, kParticleUpdateSet);
    encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
    encoder.dispatch(particleUpdateGroupCount(kParticleCapacity), 1u, 1u);
}

void ParticleVolumePass::recordVolumeUpdate(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const {
    const VolumePushConstants constants{
        .width = kVolumeDensityWidth,
        .height = kVolumeDensityHeight,
        .frameIndex = frameIndex,
        .deltaTime = kParticleFixedDeltaSeconds,
    };
    encoder.setComputePipeline(volumePipeline_);
    encoder.bindDescriptorSet(set_, kParticleUpdateSet);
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

void ParticleVolumePass::record(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const {
    if (!enabled_) {
        return;
    }
    recordParticleUpdate(encoder, frameIndex);
    recordVolumeUpdate(encoder, frameIndex);
}

void ParticleVolumePass::recordBarrier(rhi::CommandEncoder& encoder) const {
    if (!enabled_) {
        return;
    }
    const rhi::BufferBarrier barrier{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::VertexShader,
        .destinationAccess = rhi::Access::ShaderRead,
    };
    encoder.bufferBarrier(positionBuffer_.buffer, barrier);
    encoder.bufferBarrier(velocityBuffer_.buffer, barrier);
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
    if (set_.valid()) {
        rhi::freeDescriptorSet(device_, pool_, set_);
        set_ = {};
    }
    if (pool_.valid()) {
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (setLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, setLayout_);
        setLayout_ = {};
    }
    if (densityView_.valid()) {
        rhi::destroyImageView(device_, densityView_);
        densityView_ = {};
    }
    if (densityAllocation_.image.valid()) {
        rhi::destroyImage(device_, densityAllocation_);
        densityAllocation_ = {};
    }
    if (positionMapped_ != nullptr) {
        rhi::unmapMemory(device_, positionBuffer_.memory);
        positionMapped_ = nullptr;
    }
    if (velocityMapped_ != nullptr) {
        rhi::unmapMemory(device_, velocityBuffer_.memory);
        velocityMapped_ = nullptr;
    }
    if (positionBuffer_.buffer.valid()) {
        rhi::destroyBuffer(device_, positionBuffer_);
        positionBuffer_ = {};
    }
    if (velocityBuffer_.buffer.valid()) {
        rhi::destroyBuffer(device_, velocityBuffer_);
        velocityBuffer_ = {};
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
