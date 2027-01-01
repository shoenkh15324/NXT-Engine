#include <array>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/postprocess/compute_pass.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

constexpr std::uint32_t kGainSize = 1;

} // namespace

ComputePass::ComputePass(const rhi::Device& device, std::span<const std::uint32_t> computeShader)
    : device_(device) {
    NXT_ASSERT_MSG(!computeShader.empty(), "post-process compute shader가 비어 있다.");
    if (computeShader.empty()) {
        return;
    }

    shader_ = rhi::createShader(device_, computeShader);

    const std::array<rhi::DescriptorBinding, 1> storageBindings{{
        {.binding = 0,
         .type = rhi::DescriptorType::StorageImage,
         .stage = rhi::ShaderStage::Compute,
         .count = 1},
    }};
    storageLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = storageBindings});
    storagePool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = static_cast<std::uint32_t>(kFrameUniformSlots),
                                         .storageImages = static_cast<std::uint32_t>(kFrameUniformSlots)});

    const std::array<rhi::DescriptorBinding, 1> sampledBindings{{
        {.binding = 0,
         .type = rhi::DescriptorType::CombinedImageSampler,
         .stage = rhi::ShaderStage::Fragment,
         .count = 1},
    }};
    sampledLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = sampledBindings});
    sampledPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = static_cast<std::uint32_t>(kFrameUniformSlots),
                                         .combinedImageSamplers = static_cast<std::uint32_t>(kFrameUniformSlots)});

    sampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                               .magFilter = rhi::Filter::Linear,
                                               .minFilter = rhi::Filter::Linear,
                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                               .addressU = rhi::AddressMode::ClampToEdge,
                                               .addressV = rhi::AddressMode::ClampToEdge,
                                           });

    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        outputAllocations_[slot] =
            rhi::createImage(device_, rhi::ImageDesc{
                                          .extent = {.width = kGainSize, .height = kGainSize},
                                          .format = outputFormat(),
                                          .usage = rhi::ImageUsage::Storage | rhi::ImageUsage::Sampled,
                                          .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                          .mipLevels = 1,
                                      });
        outputViews_[slot] = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                               .image = outputAllocations_[slot].image,
                                                               .format = outputFormat(),
                                                               .baseMipLevel = 0,
                                                               .mipLevelCount = 1,
                                                           });

        storageSets_[slot] = rhi::allocateDescriptorSet(device_, storagePool_, storageLayout_);
        rhi::updateStorageImage(device_, storageSets_[slot], 0, outputViews_[slot]);

        sampledSets_[slot] = rhi::allocateDescriptorSet(device_, sampledPool_, sampledLayout_);
        rhi::updateCombinedImageSampler(device_, sampledSets_[slot], 0, outputViews_[slot], sampler_);
    }

    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{storageLayout_};
    pipeline_ = rhi::createComputePipeline(device_, rhi::ComputePipelineDesc{
                                                          .computeShader = shader_,
                                                          .pushConstants = {},
                                                          .descriptorSetLayouts = setLayouts,
                                                      });

    initializeOutput();
    enabled_ = true;
    NXT_LOG_INFO(Renderer, Passes, "compute pass created: output={}x{} slots={} format=rgba32f",
                 kGainSize, kGainSize, kFrameUniformSlots);
}

ComputePass::~ComputePass() {
    destroy();
}

void ComputePass::initializeOutput() {
    // 첫 프레임 전에 모든 슬롯의 gain 이미지를 흰색(1.0)으로 채우고 ShaderReadOnlyOptimal로 초기화한다.
    // 이렇게 해야 첫 프레임 그래프의 initialUsage=Sampled 전제와 실제 layout이 일치한다.
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_);
    const rhi::Fence fence = rhi::createFence(device_);
    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);
        for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
            encoder->imageBarrier(outputAllocations_[slot].image,
                                  rhi::ImageBarrier{
                                      .oldLayout = rhi::ImageLayout::Undefined,
                                      .newLayout = rhi::ImageLayout::General,
                                      .sourceStage = rhi::PipelineStage::TopOfPipe,
                                      .sourceAccess = rhi::Access::None,
                                      .destinationStage = rhi::PipelineStage::ComputeShader,
                                      .destinationAccess = rhi::Access::ShaderWrite,
                                  });
            encoder->setComputePipeline(pipeline_);
            encoder->bindDescriptorSet(storageSets_[slot], 0);
            encoder->dispatch(1, 1, 1);
            encoder->imageBarrier(outputAllocations_[slot].image,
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

std::size_t ComputePass::declare(RenderGraph& graph, ResourceRef output, PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "compute",
        .reads = {},
        .writes = {ResourceAccess{.resource = output, .usage = ResourceUsage::StorageWrite}},
        .callback = std::move(callback),
        .domain = PassDomain::Compute,
    });
}

void ComputePass::record(rhi::CommandEncoder& encoder, std::uint32_t frameIndex) const {
    if (!enabled_) {
        return;
    }

    encoder.setComputePipeline(pipeline_);
    encoder.bindDescriptorSet(storageSets_[slotForFrame(frameIndex)], 0);
    encoder.dispatch(1, 1, 1);
}

void ComputePass::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    if (!enabled_) {
        return;
    }

    if (pipeline_.valid()) {
        rhi::destroyComputePipeline(device_, pipeline_);
        pipeline_ = {};
    }
    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        if (storageSets_[slot].valid()) {
            rhi::freeDescriptorSet(device_, storagePool_, storageSets_[slot]);
            storageSets_[slot] = {};
        }
        if (sampledSets_[slot].valid()) {
            rhi::freeDescriptorSet(device_, sampledPool_, sampledSets_[slot]);
            sampledSets_[slot] = {};
        }
    }
    if (storagePool_.valid()) {
        rhi::destroyDescriptorPool(device_, storagePool_);
        storagePool_ = {};
    }
    if (sampledPool_.valid()) {
        rhi::destroyDescriptorPool(device_, sampledPool_);
        sampledPool_ = {};
    }
    if (storageLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, storageLayout_);
        storageLayout_ = {};
    }
    if (sampledLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, sampledLayout_);
        sampledLayout_ = {};
    }
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        if (outputViews_[slot].valid()) {
            rhi::destroyImageView(device_, outputViews_[slot]);
            outputViews_[slot] = {};
        }
        if (outputAllocations_[slot].image.valid()) {
            rhi::destroyImage(device_, outputAllocations_[slot]);
            outputAllocations_[slot] = {};
        }
    }
    if (shader_.valid()) {
        rhi::destroyShader(device_, shader_);
        shader_ = {};
    }

    enabled_ = false;
}

} // namespace nxt::renderer
