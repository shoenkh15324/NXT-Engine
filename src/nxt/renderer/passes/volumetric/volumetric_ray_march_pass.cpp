#include <algorithm>
#include <array>
#include <cstddef>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/passes/volumetric/volumetric_ray_march_pass.hpp>
#include <span>
#include <utility>

namespace nxt::renderer {

VolumetricRayMarchPass::VolumetricRayMarchPass(const rhi::Device& device, const VolumetricRayMarchPassDesc& desc,
                                               const VolumeTexture& volume, const VolumeTransferFunction& transfer)
    : device_(device), depthFormat_(desc.depthFormat) {
    if (!desc.enabled) {
        return;
    }
    const bool ready = volume.enabled() && !desc.vertexShader.empty() && !desc.fragmentShader.empty() &&
                       (desc.colorFormat != rhi::Format::Undefined) && (desc.depthFormat != rhi::Format::Undefined);
    if (!ready) {
        NXT_LOG_WARN(Renderer, Passes,
                     "volumetric ray march requested but volume texture, shaders, or attachment formats are "
                     "unavailable; pass disabled");
        return;
    }

    rayMarchSteps_ = std::clamp(desc.rayMarchSteps, 1u, kMaxRayMarchSteps);

    const rhi::Shader vertexShader = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragmentShader = rhi::createShader(device_, desc.fragmentShader);

    const std::array<rhi::DescriptorBinding, 2> bindings{{
        {.binding = kVolumeRayMarchTextureBinding,
         .type = rhi::DescriptorType::CombinedImageSampler,
         .stage = rhi::ShaderStage::Fragment,
         .count = 1},
        {.binding = kVolumeRayMarchTransferBinding,
         .type = rhi::DescriptorType::CombinedImageSampler,
         .stage = rhi::ShaderStage::Fragment,
         .count = 1},
    }};
    setLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    pool_ = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                   .maxSets = 1u,
                                                   .combinedImageSamplers = 2u,
                                               });

    // 6-B1·6-B3 계약: 볼륨 뷰·전송 함수 LUT는 모두 정적 자원이다. 프레임마다
    // 바뀌지 않으므로 생성 때 한 번 묶고 프레임 기록에서는 bind만 한다.
    volumeSet_ = rhi::allocateDescriptorSet(device_, pool_, setLayout_);
    rhi::updateCombinedImageSampler(device_, volumeSet_, kVolumeRayMarchTextureBinding, volume.view(),
                                    volume.sampler());
    rhi::updateCombinedImageSampler(device_, volumeSet_, kVolumeRayMarchTransferBinding, transfer.view(),
                                    transfer.sampler());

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
    NXT_LOG_INFO(Renderer, Passes, "volumetric ray march pass created: steps={} box=[{},{}] blend=alpha",
                 rayMarchSteps_, kVolumeWorldMin, kVolumeWorldMax);
}

VolumetricRayMarchPass::~VolumetricRayMarchPass() {
    destroy();
}

rhi::GraphicsPipeline VolumetricRayMarchPass::makePipeline(const rhi::Shader& vertexShader,
                                                           const rhi::Shader& fragmentShader,
                                                           rhi::Format colorFormat) const {
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{setLayout_};
    const std::array<rhi::PushConstantRange, 1> pushConstantRanges{{
        rhi::PushConstantRange{
            .stage = rhi::ShaderStage::Fragment,
            .offset = 0u,
            .size = static_cast<std::uint32_t>(sizeof(RayMarchPushConstants)),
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
        // 씬 색 위에 표준 알파 블렌드(src=SrcAlpha, dst=OneMinusSrcAlpha)로 합성한다.
        .blendEnabled = true,
        .pushConstants = pushConstantRanges,
        .descriptorSetLayouts = setLayouts,
    };
    return rhi::createGraphicsPipeline(device_, desc);
}

void VolumetricRayMarchPass::setRayMarchSteps(std::uint32_t steps) noexcept {
    rayMarchSteps_ = std::clamp(steps, 1u, kMaxRayMarchSteps);
}

void VolumetricRayMarchPass::rebindVolume(rhi::ImageView view, rhi::Sampler sampler) noexcept {
    if (!enabled_ || !volumeSet_.valid()) {
        return;
    }
    rhi::updateCombinedImageSampler(device_, volumeSet_, kVolumeRayMarchTextureBinding, view, sampler);
}

std::size_t VolumetricRayMarchPass::declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef volumeTexture,
                                            PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "volumetricRayMarch",
        .reads = {ResourceAccess{.resource = volumeTexture, .usage = ResourceUsage::Sampled}},
        .writes = {ResourceAccess{.resource = colorAttachment, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

void VolumetricRayMarchPass::record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                    const FrameContext& context) const {
    if (!enabled_) {
        return;
    }
    const auto pipelineIt = pipelines_.find(target.colorFormat);
    NXT_ASSERT_MSG((pipelineIt != pipelines_.end()) && pipelineIt->second.valid(),
                   "volumetric ray march pipeline missing");
    if ((pipelineIt == pipelines_.end()) || !pipelineIt->second.valid()) {
        return;
    }

    // 6-C3: GPU LUT는 현재 활성 tf 모델 한 행(256×1)을 담는다. 프레임에는
    // 텍셀 색 모드만 push constant로 넘기고 행 좌표는 0으로 고정한다.
    const bool texelColor = context.volumeTransferTexelColor;
    const RayMarchPushConstants constants{
        .inverseViewProjection = math::inverse(context.projection * context.view),
        .volumeMin = math::Vec4{kVolumeWorldMin, kVolumeWorldMin, kVolumeWorldMin, kVolumeTransferDensityScale},
        .volumeMax = math::Vec4{kVolumeWorldMax, kVolumeWorldMax, kVolumeWorldMax, kVolumeTransferOpacityScale},
        .march = math::Vec4{static_cast<float>(target.extent.width), static_cast<float>(target.extent.height),
                            static_cast<float>(rayMarchSteps_), 0.0f},
        .transfer = math::Vec4{0.0f, texelColor ? 1.0f : 0.0f, 1.0f, 0.0f},
    };
    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(pipelineIt->second);
    encoder.bindDescriptorSet(volumeSet_, kVolumetricRayMarchSet);
    encoder.pushConstants(rhi::ShaderStage::Fragment, std::as_bytes(std::span{&constants, 1}));
    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

void VolumetricRayMarchPass::destroy() noexcept {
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
        if (volumeSet_.valid()) {
            rhi::freeDescriptorSet(device_, pool_, volumeSet_);
            volumeSet_ = {};
        }
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (setLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, setLayout_);
        setLayout_ = {};
    }
    enabled_ = false;
}

} // namespace nxt::renderer
