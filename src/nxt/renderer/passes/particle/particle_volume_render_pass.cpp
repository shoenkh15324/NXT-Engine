#include <array>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/particle/particle_volume_render_pass.hpp>
#include <span>
#include <utility>

namespace nxt::renderer {

ParticleVolumeRenderPass::ParticleVolumeRenderPass(const rhi::Device& device, const ParticleVolumeRenderPassDesc& desc,
                                                   const ParticleVolumePass& particles)
    : device_(device), depthFormat_(desc.depthFormat) {
    if (!particles.enabled() || desc.vertexShader.empty() || desc.fragmentShader.empty()) {
        return;
    }
    if ((desc.colorFormat == rhi::Format::Undefined) || (desc.depthFormat == rhi::Format::Undefined)) {
        return;
    }

    const rhi::Shader vertexShader = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragmentShader = rhi::createShader(device_, desc.fragmentShader);

    const std::array<rhi::DescriptorBinding, 2> bindings{{
        {.binding = kParticleRenderPositionBinding,
         .type = rhi::DescriptorType::StorageBuffer,
         .stage = rhi::ShaderStage::Vertex,
         .count = 1},
        {.binding = kParticleRenderDensityBinding,
         .type = rhi::DescriptorType::CombinedImageSampler,
         .stage = rhi::ShaderStage::Fragment,
         .count = 1},
    }};
    setLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    pool_ = rhi::createDescriptorPool(device_,
                                      rhi::DescriptorPoolDesc{
                                          .maxSets = static_cast<std::uint32_t>(kParticleVolumeSlots),
                                          .combinedImageSamplers = static_cast<std::uint32_t>(kParticleVolumeSlots),
                                          .storageBuffers = static_cast<std::uint32_t>(kParticleVolumeSlots),
                                      });
    sampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                               .magFilter = rhi::Filter::Linear,
                                               .minFilter = rhi::Filter::Linear,
                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                               .addressU = rhi::AddressMode::ClampToEdge,
                                               .addressV = rhi::AddressMode::ClampToEdge,
                                           });

    capacity_ = particles.capacity();
    const std::uint64_t bytes = static_cast<std::uint64_t>(capacity_) * 4u * sizeof(float);
    for (std::size_t slot = 0; slot < kParticleVolumeSlots; ++slot) {
        const std::uint64_t frameNumber = static_cast<std::uint64_t>(slot);
        sets_[slot] = rhi::allocateDescriptorSet(device_, pool_, setLayout_);
        rhi::updateStorageBuffer(device_, sets_[slot], kParticleRenderPositionBinding,
                                 particles.positionBuffer(frameNumber), 0, bytes);
        rhi::updateCombinedImageSampler(device_, sets_[slot], kParticleRenderDensityBinding,
                                        particles.densityView(frameNumber), sampler_);
    }

    const std::array<rhi::Format, 2> colorFormats{desc.colorFormat, desc.offscreenColorFormat};
    for (std::size_t index = 0; index < colorFormats.size(); ++index) {
        const rhi::Format colorFormat = colorFormats[index];
        if ((colorFormat == rhi::Format::Undefined) || ((index == 1u) && (colorFormat == desc.colorFormat))) {
            continue;
        }
        pipelines_[colorFormat] = makePipeline(vertexShader, fragmentShader, colorFormat);
    }

    rhi::destroyShader(device_, vertexShader);
    rhi::destroyShader(device_, fragmentShader);

    enabled_ = true;
    NXT_LOG_INFO(Renderer, Passes,
                 "particle volume render pass created: particles={} slots={} topology=triangleList pointPixels={:.1f}",
                 capacity_, kParticleVolumeSlots, kParticleRenderPointPixels);
}

ParticleVolumeRenderPass::~ParticleVolumeRenderPass() {
    destroy();
}

rhi::GraphicsPipeline ParticleVolumeRenderPass::makePipeline(const rhi::Shader& vertexShader,
                                                             const rhi::Shader& fragmentShader,
                                                             rhi::Format colorFormat) const {
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{setLayout_};
    const std::array<rhi::PushConstantRange, 1> pushConstantRanges{{
        rhi::PushConstantRange{
            .stage = rhi::ShaderStage::Vertex,
            .offset = 0u,
            .size = static_cast<std::uint32_t>(sizeof(ParticleRenderPushConstants)),
        },
    }};
    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = {.bindings = {}, .attributes = {}},
        .topology = rhi::Topology::TriangleList,
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = colorFormat,
        .depthFormat = depthFormat_,
        .depth = {.testEnabled = false, .writeEnabled = false},
        .blendEnabled = false,
        .pushConstants = pushConstantRanges,
        .descriptorSetLayouts = setLayouts,
    };
    return rhi::createGraphicsPipeline(device_, desc);
}

std::size_t ParticleVolumeRenderPass::declare(RenderGraph& graph, ResourceRef colorAttachment,
                                              ResourceRef depthAttachment, ResourceRef volumeDensity,
                                              PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "particleVolumeRender",
        .reads =
            {
                ResourceAccess{.resource = volumeDensity, .usage = ResourceUsage::Sampled},
                ResourceAccess{.resource = depthAttachment, .usage = ResourceUsage::DepthRead},
            },
        .writes = {ResourceAccess{.resource = colorAttachment, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

void ParticleVolumeRenderPass::record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                      std::uint64_t frameNumber) const {
    if (!enabled_) {
        return;
    }
    const auto pipelineIt = pipelines_.find(target.colorFormat);
    NXT_ASSERT_MSG((pipelineIt != pipelines_.end()) && pipelineIt->second.valid(),
                   "particle volume render pipeline missing");
    if ((pipelineIt == pipelines_.end()) || !pipelineIt->second.valid()) {
        return;
    }

    const std::size_t slot = ParticleVolumePass::slotForFrame(frameNumber);
    const float halfPixels = kParticleRenderPointPixels * 0.5f;
    const ParticleRenderPushConstants constants{
        .halfWidthNdc = (halfPixels * 2.0f) / static_cast<float>(target.extent.width),
        .halfHeightNdc = (halfPixels * 2.0f) / static_cast<float>(target.extent.height),
    };
    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(pipelineIt->second);
    encoder.bindDescriptorSet(sets_[slot], kParticleVolumeRenderSet);
    encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&constants, 1}));
    encoder.draw(capacity_ * kParticleRenderVerticesPerParticle, 1u, 0u, 0u);
    encoder.endRenderPass();
}

void ParticleVolumeRenderPass::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

    for (auto& entry : pipelines_) {
        if (entry.second.valid()) {
            rhi::destroyGraphicsPipeline(device_, entry.second);
            entry.second = {};
        }
    }
    pipelines_.clear();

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
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    enabled_ = false;
}

} // namespace nxt::renderer
