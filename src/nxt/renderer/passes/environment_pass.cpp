#include <array>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/passes/environment_pass.hpp>
#include <utility>
#include <vector>

namespace nxt::renderer {

const EnvironmentColors& environmentColorsFor(EnvironmentPreset preset) noexcept {
    static constexpr std::array<EnvironmentColors, 3> kColors{{
        // Dark: 로드맵의 어두운 남색 하늘에 옅은 그리드.
        EnvironmentColors{.zenith = {0.02f, 0.03f, 0.08f},
                          .horizon = {0.10f, 0.13f, 0.20f},
                          .ground = {0.05f, 0.06f, 0.09f},
                          .gridMinor = {0.16f, 0.20f, 0.30f},
                          .gridMajor = {0.38f, 0.46f, 0.66f}},
        // Neutral: 로드맵의 중립 회색 하늘에 기본 명도 그리드.
        EnvironmentColors{.zenith = {0.35f, 0.42f, 0.55f},
                          .horizon = {0.70f, 0.75f, 0.82f},
                          .ground = {0.45f, 0.47f, 0.50f},
                          .gridMinor = {0.52f, 0.56f, 0.60f},
                          .gridMajor = {0.32f, 0.36f, 0.42f}},
        // Scientific: 로드맵의 대비 강한 하늘에 또렷한 그리드.
        EnvironmentColors{.zenith = {0.10f, 0.30f, 0.70f},
                          .horizon = {0.85f, 0.90f, 0.95f},
                          .ground = {0.55f, 0.58f, 0.60f},
                          .gridMinor = {0.30f, 0.55f, 0.85f},
                          .gridMajor = {0.10f, 0.35f, 0.75f}},
    }};
    return kColors[static_cast<std::size_t>(preset)];
}

EnvironmentPass::EnvironmentPass(const rhi::Device& device, const EnvironmentPassDesc& desc)
    : device_{device}, depthFormat_{desc.depthFormat} {
    const rhi::Shader skyVertex = rhi::createShader(device_, desc.skyVertexShader);
    const rhi::Shader skyFragment = rhi::createShader(device_, desc.skyFragmentShader);
    const bool hasSkyCubemap = !desc.skyCubemapFragmentShader.empty() && desc.skyCubemapLayout.valid();
    rhi::Shader skyCubemapFragment{};
    if (hasSkyCubemap) {
        skyCubemapFragment = rhi::createShader(device_, desc.skyCubemapFragmentShader);
    }
    const rhi::Shader gridVertex = rhi::createShader(device_, desc.gridVertexShader);
    const rhi::Shader gridFragment = rhi::createShader(device_, desc.gridFragmentShader);

    // 그리드는 push constant 대신 uniform buffer로 행렬과 색을 넘긴다.
    const std::array<rhi::DescriptorBinding, 1> gridBindings{rhi::DescriptorBinding{
        .binding = 0, .type = rhi::DescriptorType::UniformBuffer, .stage = rhi::ShaderStage::Fragment}};
    gridUniformLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = gridBindings});
    gridUniformPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = static_cast<std::uint32_t>(kGridUniformSlots),
                                         .uniformBuffers = static_cast<std::uint32_t>(kGridUniformSlots)});
    for (std::size_t slot = 0; slot < kGridUniformSlots; ++slot) {
        gridUniformBuffers_[slot] = rhi::createBuffer(
            device_, rhi::BufferDesc{.size = kGridPushConstantSize, .usage = rhi::BufferUsage::Uniform});
        gridUniformMapped_[slot] = rhi::mapMemory(device_, gridUniformBuffers_[slot].memory, 0, kGridPushConstantSize);
        gridUniformSets_[slot] = rhi::allocateDescriptorSet(device_, gridUniformPool_, gridUniformLayout_);
        rhi::updateUniformBuffer(device_, gridUniformSets_[slot], 0, gridUniformBuffers_[slot].buffer, 0,
                                 kGridPushConstantSize);
    }

    const std::array<rhi::PushConstantRange, 1> skyRanges{
        {rhi::PushConstantRange{.stage = rhi::ShaderStage::Fragment, .offset = 0, .size = kSkyPushConstantSize}}};
    const std::array<rhi::DescriptorSetLayout, 1> skyCubemapSetLayouts{desc.skyCubemapLayout};
    const std::array<rhi::DescriptorSetLayout, 1> gridSetLayouts{gridUniformLayout_};

    // 직접 경로(swapchain 형식)와 offscreen 경로(회피 형식)의 파이프라인을 모두
    // 생성 때 만들어 둔다. record 시에는 target.colorFormat으로 고르기만 한다.
    const std::array<rhi::Format, 2> colorFormats{desc.colorFormat, desc.offscreenColorFormat};
    for (std::size_t index = 0; index < colorFormats.size(); ++index) {
        const rhi::Format colorFormat = colorFormats[index];
        if ((colorFormat == rhi::Format::Undefined) ||
            ((index == 1) && (colorFormat == desc.colorFormat))) {
            continue;
        }
        skyPipelines_[colorFormat] =
            makePipeline(skyVertex, skyFragment, colorFormat,
                         rhi::DepthState{.testEnabled = false, .writeEnabled = false}, false, skyRanges, {});
        if (hasSkyCubemap) {
            skyCubemapPipelines_[colorFormat] =
                makePipeline(skyVertex, skyCubemapFragment, colorFormat,
                             rhi::DepthState{.testEnabled = false, .writeEnabled = false}, false, skyRanges,
                             skyCubemapSetLayouts);
        }
        gridPipelines_[colorFormat] =
            makePipeline(gridVertex, gridFragment, colorFormat,
                         rhi::DepthState{.testEnabled = true,
                                         .writeEnabled = false,
                                         .compareOp = rhi::CompareOp::LessOrEqual},
                         true, {}, gridSetLayouts);
    }

    rhi::destroyShader(device_, skyVertex);
    rhi::destroyShader(device_, skyFragment);
    if (hasSkyCubemap) {
        rhi::destroyShader(device_, skyCubemapFragment);
    }
    rhi::destroyShader(device_, gridVertex);
    rhi::destroyShader(device_, gridFragment);
}

EnvironmentPass::~EnvironmentPass() {
    destroy();
}

void EnvironmentPass::destroy() noexcept {
    for (auto& entry : skyPipelines_) {
        if (entry.second.valid()) {
            rhi::destroyGraphicsPipeline(device_, entry.second);
            entry.second = {};
        }
    }
    skyPipelines_.clear();
    for (auto& entry : skyCubemapPipelines_) {
        if (entry.second.valid()) {
            rhi::destroyGraphicsPipeline(device_, entry.second);
            entry.second = {};
        }
    }
    skyCubemapPipelines_.clear();
    for (auto& entry : gridPipelines_) {
        if (entry.second.valid()) {
            rhi::destroyGraphicsPipeline(device_, entry.second);
            entry.second = {};
        }
    }
    gridPipelines_.clear();
    if (gridUniformPool_.valid()) {
        rhi::destroyDescriptorPool(device_, gridUniformPool_);
        gridUniformPool_ = {};
    }
    for (std::size_t slot = 0; slot < kGridUniformSlots; ++slot) {
        if (gridUniformMapped_[slot] != nullptr) {
            rhi::unmapMemory(device_, gridUniformBuffers_[slot].memory);
            gridUniformMapped_[slot] = nullptr;
        }
        if (gridUniformBuffers_[slot].buffer.valid()) {
            rhi::destroyBuffer(device_, gridUniformBuffers_[slot]);
        }
        gridUniformBuffers_[slot] = {};
    }
    if (gridUniformLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, gridUniformLayout_);
        gridUniformLayout_ = {};
    }
}

rhi::GraphicsPipeline EnvironmentPass::makePipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                    rhi::Format colorFormat, const rhi::DepthState& depth,
                                                    bool blendEnabled,
                                                    std::span<const rhi::PushConstantRange> pushRanges,
                                                    std::span<const rhi::DescriptorSetLayout> setLayouts) const {
    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = {.bindings = {}, .attributes = {}},
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = colorFormat,
        .depthFormat = depthFormat_,
        .depth = depth,
        .blendEnabled = blendEnabled,
        .pushConstants = pushRanges,
        .descriptorSetLayouts = setLayouts,
    };
    return rhi::createGraphicsPipeline(device_, desc);
}

std::size_t EnvironmentPass::declareSky(RenderGraph& graph, ResourceRef colorAttachment,
                                        std::optional<ResourceRef> environmentSampled,
                                        PassCallback callback) const {
    std::vector<ResourceAccess> reads;
    if (environmentSampled.has_value()) {
        // 5-D3: cubemap 스카이는 IBLProbe의 pre-filtered 큐브맵을 샘플링한다.
        reads.push_back(ResourceAccess{
            .resource = *environmentSampled,
            .usage = ResourceUsage::Sampled,
        });
    }
    return graph.addPass(PassDesc{
        .name = "sky",
        .reads = std::move(reads),
        .writes = {ResourceAccess{.resource = colorAttachment, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

std::size_t EnvironmentPass::declareGrid(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                                         PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "grid",
        .reads = {ResourceAccess{.resource = depthAttachment, .usage = ResourceUsage::DepthRead}},
        .writes = {ResourceAccess{.resource = colorAttachment, .usage = ResourceUsage::ColorAttachment}},
        .callback = std::move(callback),
    });
}

void EnvironmentPass::recordSky(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                const FrameContext& context, const rhi::DescriptorSet& skyCubemapSet) const {
    const auto cubemapIt = skyCubemapPipelines_.find(target.colorFormat);
    const bool useCubemap = (context.environment.skybox == SkyboxMode::Cubemap) && skyCubemapSet.valid() &&
                            (cubemapIt != skyCubemapPipelines_.end()) && cubemapIt->second.valid();
    const auto proceduralIt = skyPipelines_.find(target.colorFormat);
    NXT_ASSERT_MSG((proceduralIt != skyPipelines_.end()) && proceduralIt->second.valid(), "스카이 파이프라인이 없다.");
    const rhi::GraphicsPipeline& pipeline = useCubemap ? cubemapIt->second : proceduralIt->second;

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(pipeline);
    if (useCubemap) {
        encoder.bindDescriptorSet(skyCubemapSet, 0);
    }

    const EnvironmentColors& colors = environmentColorsFor(context.environment.preset);
    const math::Vec3 cameraPos = math::transformPoint(math::inverse(context.view), math::Vec3{});
    const float swapRb = (target.colorFormat != context.colorFormat) ? 1.0f : 0.0f;
    const SkyPushConstants constants{
        .inverseViewProjection = math::inverse(context.projection * context.view),
        .zenith = math::Vec4{colors.zenith.x, colors.zenith.y, colors.zenith.z, 0.0f},
        .horizon = math::Vec4{colors.horizon.x, colors.horizon.y, colors.horizon.z, 0.0f},
        .ground = math::Vec4{colors.ground.x, colors.ground.y, colors.ground.z, 0.0f},
        .cameraPos = math::Vec4{cameraPos.x, cameraPos.y, cameraPos.z, swapRb},
    };
    encoder.pushConstants(rhi::ShaderStage::Fragment, std::as_bytes(std::span{&constants, 1}));

    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

void EnvironmentPass::recordGrid(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                 const FrameContext& context) const {
    const auto pipelineIt = gridPipelines_.find(target.colorFormat);
    NXT_ASSERT_MSG((pipelineIt != gridPipelines_.end()) && pipelineIt->second.valid(), "그리드 파이프라인이 없다.");

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(pipelineIt->second);

    const EnvironmentColors& colors = environmentColorsFor(context.environment.preset);
    const math::Vec3 cameraPos = math::transformPoint(math::inverse(context.view), math::Vec3{});
    const float swapRb = (target.colorFormat != context.colorFormat) ? 1.0f : 0.0f;
    const GridPushConstants constants{
        .inverseViewProjection = math::inverse(context.projection * context.view),
        .viewProjection = context.projection * context.view,
        .minor = math::Vec4{colors.gridMinor.x, colors.gridMinor.y, colors.gridMinor.z, swapRb},
        .major = math::Vec4{colors.gridMajor.x, colors.gridMajor.y, colors.gridMajor.z, context.environment.gridScale},
        .axisX = math::Vec4{colors.axisX.x, colors.axisX.y, colors.axisX.z, 0.0f},
        .axisZ = math::Vec4{colors.axisZ.x, colors.axisZ.y, colors.axisZ.z, 0.0f},
        .cameraPosition = math::Vec4{cameraPos.x, cameraPos.y, cameraPos.z, 0.0f},
    };
    const std::size_t slot = static_cast<std::size_t>(context.frameIndex) % kGridUniformSlots;
    std::memcpy(gridUniformMapped_[slot], &constants, sizeof(constants));
    encoder.bindDescriptorSet(gridUniformSets_[slot], 0);

    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

} // namespace nxt::renderer
