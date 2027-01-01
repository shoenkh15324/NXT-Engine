#include <algorithm>
#include <array>
#include <cstddef>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/passes/postprocess/post_process_pass.hpp>
#include <span>
#include <utility>

namespace nxt::renderer {

namespace {

constexpr float kBloomThreshold = 1.0f;
constexpr float kBloomKnee = 0.5f;
constexpr float kBloomStrength = 0.25f;

struct alignas(16) PostProcessPush {
    math::Vec4 params{};
    math::Vec4 extent{};
};

static_assert(sizeof(PostProcessPush) == 32);

constexpr std::uint32_t kPostProcessPushConstantSize = static_cast<std::uint32_t>(sizeof(PostProcessPush));

} // namespace

PostProcessPass::PostProcessPass(const rhi::Device& device, const PostProcessPassDesc& desc) : device_(device) {
    const bool shadersPresent = !desc.vertexShader.empty() && !desc.bloomExtractFragmentShader.empty() &&
                                !desc.bloomBlurFragmentShader.empty() && !desc.tonemapFragmentShader.empty();
    if (!desc.enabled || !shadersPresent) {
        if (desc.enabled) {
            NXT_LOG_WARN(Renderer, Passes, "postprocess requested but postprocess shaders are missing; pass disabled");
        }
        return;
    }
    NXT_ASSERT_MSG(desc.colorFormat != rhi::Format::Undefined, "postprocess 출력 색 형식이 정해지지 않았다.");
    NXT_ASSERT_MSG(desc.depthFormat != rhi::Format::Undefined, "postprocess 깊이 형식이 정해지지 않았다.");

    exposure_ = std::max(0.0f, desc.exposure);
    colorFormat_ = desc.colorFormat;
    depthFormat_ = desc.depthFormat;

    const std::array<rhi::DescriptorBinding, 1> singleBindings{{
        {.binding = 0, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
    }};
    singleLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = singleBindings});

    const std::array<rhi::DescriptorBinding, 2> dualBindings{{
        {.binding = 0, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
        {.binding = 1, .type = rhi::DescriptorType::CombinedImageSampler, .stage = rhi::ShaderStage::Fragment},
    }};
    dualLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = dualBindings});

    const std::uint32_t slotCount = static_cast<std::uint32_t>(kFrameUniformSlots);
    pool_ = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                   .maxSets = 4u * slotCount,
                                                   .combinedImageSamplers = 5u * slotCount,
                                               });

    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        extractSets_[slot] = rhi::allocateDescriptorSet(device_, pool_, singleLayout_);
        blurHSets_[slot] = rhi::allocateDescriptorSet(device_, pool_, singleLayout_);
        blurVSets_[slot] = rhi::allocateDescriptorSet(device_, pool_, singleLayout_);
        tonemapSets_[slot] = rhi::allocateDescriptorSet(device_, pool_, dualLayout_);
    }

    sampler_ = rhi::createSampler(device_, rhi::SamplerDesc{
                                               .magFilter = rhi::Filter::Linear,
                                               .minFilter = rhi::Filter::Linear,
                                               .mipmapMode = rhi::MipmapMode::Nearest,
                                               .addressU = rhi::AddressMode::ClampToEdge,
                                               .addressV = rhi::AddressMode::ClampToEdge,
                                           });

    const rhi::Shader vertex = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader bloomExtract = rhi::createShader(device_, desc.bloomExtractFragmentShader);
    const rhi::Shader bloomBlur = rhi::createShader(device_, desc.bloomBlurFragmentShader);
    const rhi::Shader tonemap = rhi::createShader(device_, desc.tonemapFragmentShader);

    extractPipeline_ = makePipeline(vertex, bloomExtract, kHdrColorFormat, singleLayout_);
    blurPipeline_ = makePipeline(vertex, bloomBlur, kHdrColorFormat, singleLayout_);
    tonemapPipeline_ = makePipeline(vertex, tonemap, colorFormat_, dualLayout_);

    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, bloomExtract);
    rhi::destroyShader(device_, bloomBlur);
    rhi::destroyShader(device_, tonemap);

    enabled_ = true;
    NXT_LOG_INFO(Renderer, Passes, "postprocess pass created: exposure={:.2f} pipelines=3 slots={}", exposure_,
                 kFrameUniformSlots);
}

PostProcessPass::~PostProcessPass() {
    destroy();
}

std::uint64_t PostProcessPass::transientMemoryBytes(rhi::Extent2D extent) noexcept {
    const std::uint64_t width = extent.width;
    const std::uint64_t height = extent.height;
    const std::uint64_t bloomWidth = std::max<std::uint64_t>(1u, width / 2u);
    const std::uint64_t bloomHeight = std::max<std::uint64_t>(1u, height / 2u);
    // hdrScene(RGBA32F 1장) + bloom 추출/임시/결과(half-res RGBA32F 3장).
    return (width * height + 3u * bloomWidth * bloomHeight) * 16u;
}

rhi::GraphicsPipeline PostProcessPass::makePipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                    rhi::Format colorFormat,
                                                    const rhi::DescriptorSetLayout& setLayout) const {
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{setLayout};
    const std::array<rhi::PushConstantRange, 1> pushRange{{
        rhi::PushConstantRange{.stage = rhi::ShaderStage::Fragment, .offset = 0, .size = kPostProcessPushConstantSize},
    }};
    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = {.bindings = {}, .attributes = {}},
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = colorFormat,
        .depthFormat = depthFormat_,
        .depth = {.testEnabled = false, .writeEnabled = false},
        .blendEnabled = false,
        .pushConstants = pushRange,
        .descriptorSetLayouts = setLayouts,
    };
    return rhi::createGraphicsPipeline(device_, desc);
}

std::size_t PostProcessPass::declareBloomExtract(RenderGraph& graph, ResourceRef source, ResourceRef destination,
                                                 PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "bloomExtract",
        .reads = {ResourceAccess{.resource = source, .usage = ResourceUsage::Sampled}},
        .writes = {ResourceAccess{.resource = destination, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

std::size_t PostProcessPass::declareBloomBlur(RenderGraph& graph, ResourceRef source, ResourceRef destination,
                                              bool horizontal, PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = horizontal ? "bloomBlurH" : "bloomBlurV",
        .reads = {ResourceAccess{.resource = source, .usage = ResourceUsage::Sampled}},
        .writes = {ResourceAccess{.resource = destination, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

std::size_t PostProcessPass::declareTonemap(RenderGraph& graph, ResourceRef hdrSource, ResourceRef bloomSource,
                                            ResourceRef destination, PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "tonemap",
        .reads = {ResourceAccess{.resource = hdrSource, .usage = ResourceUsage::Sampled},
                  ResourceAccess{.resource = bloomSource, .usage = ResourceUsage::Sampled}},
        .writes = {ResourceAccess{.resource = destination, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

void PostProcessPass::recordBloomExtract(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                         std::uint32_t frameIndex, rhi::ImageView source) const {
    if (!enabled_) {
        return;
    }
    NXT_ASSERT_MSG(source.valid(), "bloom extract source view가 유효하지 않다.");
    const std::size_t slot = slotForFrame(frameIndex);
    rhi::updateCombinedImageSampler(device_, extractSets_[slot], 0, source, sampler_);

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(extractPipeline_);
    encoder.bindDescriptorSet(extractSets_[slot], 0);
    const PostProcessPush push{
        .params = math::Vec4{kBloomThreshold, kBloomKnee, 0.0f, 0.0f},
        .extent =
            math::Vec4{static_cast<float>(target.extent.width), static_cast<float>(target.extent.height), 0.0f, 0.0f},
    };
    encoder.pushConstants(rhi::ShaderStage::Fragment, std::as_bytes(std::span{&push, 1}));
    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

void PostProcessPass::recordBloomBlur(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                      std::uint32_t frameIndex, rhi::ImageView source, bool horizontal) const {
    if (!enabled_) {
        return;
    }
    NXT_ASSERT_MSG(source.valid(), "bloom blur source view가 유효하지 않다.");
    const std::size_t slot = slotForFrame(frameIndex);
    const rhi::DescriptorSet set = horizontal ? blurHSets_[slot] : blurVSets_[slot];
    rhi::updateCombinedImageSampler(device_, set, 0, source, sampler_);

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(blurPipeline_);
    encoder.bindDescriptorSet(set, 0);
    const PostProcessPush push{
        .params = math::Vec4{horizontal ? 1.0f : 0.0f, horizontal ? 0.0f : 1.0f, 0.0f, 0.0f},
        .extent =
            math::Vec4{static_cast<float>(target.extent.width), static_cast<float>(target.extent.height), 0.0f, 0.0f},
    };
    encoder.pushConstants(rhi::ShaderStage::Fragment, std::as_bytes(std::span{&push, 1}));
    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

void PostProcessPass::recordTonemap(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                    std::uint32_t frameIndex, rhi::ImageView hdrSource,
                                    rhi::ImageView bloomSource) const {
    if (!enabled_) {
        return;
    }
    NXT_ASSERT_MSG(hdrSource.valid(), "tonemap HDR view가 유효하지 않다.");
    NXT_ASSERT_MSG(bloomSource.valid(), "tonemap bloom view가 유효하지 않다.");
    const std::size_t slot = slotForFrame(frameIndex);
    const rhi::DescriptorSet& set = tonemapSets_[slot];
    rhi::updateCombinedImageSampler(device_, set, 0, hdrSource, sampler_);
    rhi::updateCombinedImageSampler(device_, set, 1, bloomSource, sampler_);

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(tonemapPipeline_);
    encoder.bindDescriptorSet(set, 0);
    const PostProcessPush push{
        .params = math::Vec4{exposure_, kBloomStrength, 0.0f, 0.0f},
        .extent =
            math::Vec4{static_cast<float>(target.extent.width), static_cast<float>(target.extent.height), 0.0f, 0.0f},
    };
    encoder.pushConstants(rhi::ShaderStage::Fragment, std::as_bytes(std::span{&push, 1}));
    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

void PostProcessPass::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    if (!enabled_) {
        return;
    }

    if (extractPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, extractPipeline_);
        extractPipeline_ = {};
    }
    if (blurPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, blurPipeline_);
        blurPipeline_ = {};
    }
    if (tonemapPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, tonemapPipeline_);
        tonemapPipeline_ = {};
    }
    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        if (extractSets_[slot].valid()) {
            rhi::freeDescriptorSet(device_, pool_, extractSets_[slot]);
            extractSets_[slot] = {};
        }
        if (blurHSets_[slot].valid()) {
            rhi::freeDescriptorSet(device_, pool_, blurHSets_[slot]);
            blurHSets_[slot] = {};
        }
        if (blurVSets_[slot].valid()) {
            rhi::freeDescriptorSet(device_, pool_, blurVSets_[slot]);
            blurVSets_[slot] = {};
        }
        if (tonemapSets_[slot].valid()) {
            rhi::freeDescriptorSet(device_, pool_, tonemapSets_[slot]);
            tonemapSets_[slot] = {};
        }
    }
    if (pool_.valid()) {
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (singleLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, singleLayout_);
        singleLayout_ = {};
    }
    if (dualLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, dualLayout_);
        dualLayout_ = {};
    }
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    enabled_ = false;
}

} // namespace nxt::renderer
