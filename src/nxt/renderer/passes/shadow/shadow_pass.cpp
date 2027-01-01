#include <array>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/passes/shadow/shadow_pass.hpp>
#include <span>

namespace nxt::renderer {

namespace {

constexpr std::uint32_t kShadowVertexBinding = 0;

constexpr std::array<rhi::VertexAttribute, 1> kShadowVertexAttributes{
    {
        {.location = 0, .offset = 0, .format = rhi::Format::R32G32B32Sfloat},
    },
};

constexpr std::array<rhi::VertexBufferBinding, 1> kShadowVertexBindings{
    {
        {.binding = kShadowVertexBinding, .stride = kCpuVertexStride, .inputRate = rhi::VertexInputRate::Vertex},
    },
};

} // namespace

ShadowPass::ShadowPass(const rhi::Device& device, const ShadowPassDesc& desc)
    : device_{device}, enabled_{desc.enabled}, pcfEnabled_{desc.pcfEnabled} {
    if (!enabled_) {
        return;
    }
    NXT_ASSERT_MSG(desc.size > 0, "그림자 맵 크기는 1 이상이어야 한다.");

    size_ = desc.size;
    createResources(size_);
    createPipeline(desc);

    NXT_LOG_INFO(Renderer, Passes, "shadow pass created: size={} format={} pcf={} biasConstant={} biasSlope={}", size_,
                 static_cast<int>(kShadowMapFormat), pcfEnabled_, kShadowDepthBiasConstantFactor,
                 kShadowDepthBiasSlopeFactor);
}

ShadowPass::~ShadowPass() {
    destroy();
}

void ShadowPass::destroy() noexcept {
    if (pipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, pipeline_);
        pipeline_ = {};
    }
    if (sampler_.valid()) {
        rhi::destroySampler(device_, sampler_);
        sampler_ = {};
    }
    if (samplerView_.valid()) {
        rhi::destroyImageView(device_, samplerView_);
        samplerView_ = {};
    }
    if (view_.valid()) {
        rhi::destroyImageView(device_, view_);
        view_ = {};
    }
    if (image_.image.valid()) {
        rhi::destroyImage(device_, image_);
        image_ = {};
    }
    enabled_ = false;
    pcfEnabled_ = false;
    size_ = 0;
}

void ShadowPass::createResources(std::uint32_t size) {
    image_ = rhi::createImage(device_, rhi::ImageDesc{
                                           .extent = {size, size},
                                           .format = kShadowMapFormat,
                                           .usage = rhi::ImageUsage::DepthStencilAttachment | rhi::ImageUsage::Sampled,
                                           .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                           .mipLevels = 1,
                                       });
    // 깊이 부착물용 view는 형식에서 유도한 Depth+Stencil 측면을 쓴다.
    view_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                              .image = image_.image,
                                              .format = kShadowMapFormat,
                                              .baseMipLevel = 0,
                                              .mipLevelCount = 1,
                                          });
    // 비교 샘플러로 읽는 view는 깊이 측면만 가져야 한다.
    samplerView_ = rhi::createImageView(device_, rhi::ImageViewDesc{
                                                     .image = image_.image,
                                                     .format = kShadowMapFormat,
                                                     .baseMipLevel = 0,
                                                     .mipLevelCount = 1,
                                                     .aspect = rhi::ImageAspect::Depth,
                                                 });
    sampler_ = rhi::createSampler(device_, shadowSamplerDesc());
}

void ShadowPass::createPipeline(const ShadowPassDesc& desc) {
    const rhi::Shader vertexShader = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragmentShader = rhi::createShader(device_, desc.fragmentShader);

    const std::array<rhi::PushConstantRange, 1> pushRanges{{rhi::PushConstantRange{
        .stage = rhi::ShaderStage::Vertex,
        .offset = 0,
        .size = kShadowPushConstantSize,
    }}};

    // 4-C2: slope-scaled depth bias를 그림자 패스 래스터라이저 상태로 적용한다.
    pipeline_ =
        rhi::createGraphicsPipeline(device_, rhi::GraphicsPipelineDesc{
                                                 .vertexShader = vertexShader,
                                                 .fragmentShader = fragmentShader,
                                                 .vertexLayout =
                                                     {
                                                         .bindings = kShadowVertexBindings,
                                                         .attributes = kShadowVertexAttributes,
                                                     },
                                                 .rasterizer =
                                                     {
                                                         .cullMode = rhi::CullMode::None,
                                                         .frontFace = rhi::FrontFace::CounterClockwise,
                                                         .depthBiasEnable = true,
                                                         .depthBiasConstantFactor = kShadowDepthBiasConstantFactor,
                                                         .depthBiasSlopeFactor = kShadowDepthBiasSlopeFactor,
                                                         .depthBiasClamp = kShadowDepthBiasClamp,
                                                     },
                                                 .colorFormat = rhi::Format::Undefined,
                                                 .depthFormat = kShadowMapFormat,
                                                 .depth =
                                                     {
                                                         .testEnabled = true,
                                                         .writeEnabled = true,
                                                         .compareOp = rhi::CompareOp::Less,
                                                     },
                                                 .blendEnabled = false,
                                                 .pushConstants = pushRanges,
                                                 .descriptorSetLayouts = {},
                                             });

    rhi::destroyShader(device_, vertexShader);
    rhi::destroyShader(device_, fragmentShader);
}

void ShadowPass::record(rhi::CommandEncoder& encoder, const World& world, const MeshRegistry& meshes,
                        const ShadowMatrix& matrix) const {
    if (!valid()) {
        return;
    }

    const rhi::RenderPassDesc target{
        .color = {},
        .colorFormat = rhi::Format::Undefined,
        .extent = {size_, size_},
        .depth = view_,
        .depthFormat = kShadowMapFormat,
        .clearDepth = 1.0f,
        .depthLoadOp = rhi::AttachmentLoadOp::Clear,
        .storeDepth = true,
        .depthFinalLayout = rhi::ImageLayout::DepthStencilAttachmentOptimal,
    };

    encoder.beginRenderPass(target);
    encoder.setViewport(target.extent);
    encoder.setScissor(target.extent);
    encoder.setPipeline(pipeline_);

    std::size_t draws = 0;
    if (matrix.valid) {
        const GpuMeshEntry* boundEntry = nullptr;
        for (const SceneProxy& object : world.objects()) {
            if ((object.space != ObjectSpace::World) || !object.castsShadow) {
                continue;
            }

            const GpuMeshEntry* entry = meshes.find(object.mesh);
            if (entry == nullptr) {
                continue;
            }

            if (boundEntry != entry) {
                encoder.setVertexBuffer(kShadowVertexBinding, entry->mesh.vertexBuffer.buffer);
                if (entry->draw.indexed()) {
                    encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
                }
                boundEntry = entry;
            }

            const ShadowPushConstants constants{.lightViewProjection = matrix.viewProjection * object.model};
            encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&constants, 1}));

            if (entry->draw.indexed()) {
                encoder.drawIndexed(entry->draw.indexCount, 1, entry->draw.firstIndex, entry->draw.vertexOffset, 0);
            } else {
                encoder.draw(entry->draw.vertexCount, 1, entry->draw.firstVertex, 0);
            }
            ++draws;
        }
    }

    encoder.endRenderPass();

    if (draws != lastLoggedDraws_) {
        NXT_LOG_INFO(Renderer, Passes, "shadow: draws={} size={}", draws, size_);
        lastLoggedDraws_ = draws;
    }
}

std::size_t ShadowPass::declare(RenderGraph& graph, ResourceRef shadowMap, PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "shadow",
        .reads = {},
        .writes = {ResourceAccess{
            .resource = shadowMap,
            .usage = ResourceUsage::DepthWrite,
        }},
        .callback = std::move(callback),
    });
}

} // namespace nxt::renderer
