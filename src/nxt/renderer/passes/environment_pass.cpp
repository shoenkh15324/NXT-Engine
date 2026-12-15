#include <array>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/passes/environment_pass.hpp>
#include <utility>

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

EnvironmentPass::EnvironmentPass(const rhi::Device& device, rhi::Format colorFormat, rhi::Format depthFormat,
                                 std::span<const std::uint32_t> skyVertexShader,
                                 std::span<const std::uint32_t> skyFragmentShader,
                                 std::span<const std::uint32_t> gridVertexShader,
                                 std::span<const std::uint32_t> gridFragmentShader)
    : device_{device}, colorFormat_{colorFormat}, depthFormat_{depthFormat} {
    const rhi::Shader skyVertex = rhi::createShader(device_, skyVertexShader);
    const rhi::Shader skyFragment = rhi::createShader(device_, skyFragmentShader);
    const rhi::Shader gridVertex = rhi::createShader(device_, gridVertexShader);
    const rhi::Shader gridFragment = rhi::createShader(device_, gridFragmentShader);

    const std::array<rhi::PushConstantRange, 1> skyRanges{
        {rhi::PushConstantRange{.stage = rhi::ShaderStage::Fragment, .offset = 0, .size = kSkyPushConstantSize}}};
    skyPipeline_ = makePipeline(skyVertex, skyFragment,
                                rhi::DepthState{.testEnabled = false, .writeEnabled = false}, false, skyRanges, {});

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

    const std::array<rhi::DescriptorSetLayout, 1> gridSetLayouts{gridUniformLayout_};
    gridPipeline_ = makePipeline(gridVertex, gridFragment,
                                 rhi::DepthState{.testEnabled = true,
                                                  .writeEnabled = false,
                                                  .compareOp = rhi::CompareOp::LessOrEqual},
                                 true, {}, gridSetLayouts);

    rhi::destroyShader(device_, skyVertex);
    rhi::destroyShader(device_, skyFragment);
    rhi::destroyShader(device_, gridVertex);
    rhi::destroyShader(device_, gridFragment);
}

EnvironmentPass::~EnvironmentPass() {
    destroy();
}

void EnvironmentPass::destroy() noexcept {
    if (skyPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, skyPipeline_);
        skyPipeline_ = {};
    }
    if (gridPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, gridPipeline_);
        gridPipeline_ = {};
    }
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
                                                    const rhi::DepthState& depth, bool blendEnabled,
                                                    std::span<const rhi::PushConstantRange> pushRanges,
                                                    std::span<const rhi::DescriptorSetLayout> setLayouts) const {
    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = {.binding = 0, .stride = 0, .attributes = {}},
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = colorFormat_,
        .depthFormat = depthFormat_,
        .depth = depth,
        .blendEnabled = blendEnabled,
        .pushConstants = pushRanges,
        .descriptorSetLayouts = setLayouts,
    };
    return rhi::createGraphicsPipeline(device_, desc);
}

std::size_t EnvironmentPass::declareSky(RenderGraph& graph, ResourceRef colorAttachment, PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "sky",
        .reads = {},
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
                                const FrameContext& context) const {
    NXT_ASSERT_MSG(skyPipeline_.valid(), "스카이 파이프라인이 없다.");

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(skyPipeline_);

    const EnvironmentColors& colors = environmentColorsFor(context.environment.preset);
    const math::Vec3 cameraPos = math::transformPoint(math::inverse(context.view), math::Vec3{});
    const SkyPushConstants constants{
        .inverseViewProjection = math::inverse(context.projection * context.view),
        .zenith = {colors.zenith.x, colors.zenith.y, colors.zenith.z, 0.0f},
        .horizon = {colors.horizon.x, colors.horizon.y, colors.horizon.z, 0.0f},
        .ground = {colors.ground.x, colors.ground.y, colors.ground.z, 0.0f},
        .cameraPos = {cameraPos.x, cameraPos.y, cameraPos.z, 0.0f},
    };
    encoder.pushConstants(rhi::ShaderStage::Fragment, std::as_bytes(std::span{&constants, 1}));

    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

void EnvironmentPass::recordGrid(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                                 const FrameContext& context) const {
    NXT_ASSERT_MSG(gridPipeline_.valid(), "그리드 파이프라인이 없다.");

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(gridPipeline_);

    const EnvironmentColors& colors = environmentColorsFor(context.environment.preset);
    const math::Vec3 cameraPos = math::transformPoint(math::inverse(context.view), math::Vec3{});
    const GridPushConstants constants{
        .inverseViewProjection = math::inverse(context.projection * context.view),
        .viewProjection = context.projection * context.view,
        .minor = {colors.gridMinor.x, colors.gridMinor.y, colors.gridMinor.z, 0.0f},
        .major = {colors.gridMajor.x, colors.gridMajor.y, colors.gridMajor.z, context.environment.gridScale},
        .axisX = {colors.axisX.x, colors.axisX.y, colors.axisX.z, 0.0f},
        .axisZ = {colors.axisZ.x, colors.axisZ.y, colors.axisZ.z, 0.0f},
        .cameraPosition = {cameraPos.x, cameraPos.y, cameraPos.z, 0.0f},
    };
    const std::size_t slot = static_cast<std::size_t>(context.frameIndex) % kGridUniformSlots;
    std::memcpy(gridUniformMapped_[slot], &constants, sizeof(constants));
    encoder.bindDescriptorSet(gridUniformSets_[slot], 0);

    encoder.draw(3, 1, 0, 0);
    encoder.endRenderPass();
}

} // namespace nxt::renderer
