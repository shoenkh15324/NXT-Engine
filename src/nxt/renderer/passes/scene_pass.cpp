#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/mesh/mesh.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/object_push_constants.hpp>
#include <nxt/renderer/passes/scene_pass.hpp>
#include <nxt/renderer/passes/scene_shader_contract.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <span>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

/// @brief 정점 버퍼를 묶는 번호이다. 지금은 버퍼 하나만 쓴다.
constexpr std::uint32_t kVertexBinding = 0;

/// @brief 단위 삼각형의 정점 수이다. draw마다 이 수만큼 그린다.
constexpr std::uint32_t kUnitTriangleVertexCount = 3;

/**
 * @brief MeshVertex를 셰이더의 location에 잇는 배치이다.
 *
 * 2-B3은 UV를 location 1로, 4-B1은 노멀을 location 2로 연결한다. 단위 삼각형은
 * 텍스처를 쓰지 않지만 셰이더가 두 입력을 정적으로 읽으므로 자리를 채워야 한다.
 */
constexpr std::array<rhi::VertexAttribute, 3> kVertexAttributes{{
    {.location = 0,
     .offset = static_cast<std::uint32_t>(offsetof(MeshVertex, position)),
     .format = rhi::Format::R32G32B32Sfloat},
    {.location = 1,
     .offset = static_cast<std::uint32_t>(offsetof(MeshVertex, texCoord)),
     .format = rhi::Format::R32G32Sfloat},
    {.location = 2,
     .offset = static_cast<std::uint32_t>(offsetof(MeshVertex, normal)),
     .format = rhi::Format::R32G32B32Sfloat},
}};

/**
 * @brief 업로드 메시(CpuVertex)를 셰이더에 잇는 배치이다.
 *
 * CpuVertex는 position(float3) 뒤에 texCoord(float2)가 오므로 stride는
 * 32(position 12 + texCoord 8 + normal 12)이고 UV 오프셋은 12다.
 */
constexpr std::array<rhi::VertexAttribute, 3> kIndexedVertexAttributes{{
    {.location = 0, .offset = 0, .format = rhi::Format::R32G32B32Sfloat},
    {.location = 1, .offset = 12, .format = rhi::Format::R32G32Sfloat},
    {.location = 2, .offset = 20, .format = rhi::Format::R32G32B32Sfloat},
}};

/// @brief 모든 오브젝트가 공유하는 단위 삼각형 정점이다.
constexpr std::array<MeshVertex, 3> kUnitTriangleVertices{{
    {
        .position = {-0.5f, -0.5f, 0.0f},
        .color = {1.0f, 1.0f, 1.0f},
        .texCoord = {0.0f, 1.0f},
        .normal = {0.0f, 0.0f, 1.0f},
    },
    {
        .position = {0.5f, -0.5f, 0.0f},
        .color = {1.0f, 1.0f, 1.0f},
        .texCoord = {1.0f, 1.0f},
        .normal = {0.0f, 0.0f, 1.0f},
    },
    {
        .position = {0.0f, 0.5f, 0.0f},
        .color = {1.0f, 1.0f, 1.0f},
        .texCoord = {0.5f, 0.0f},
        .normal = {0.0f, 0.0f, 1.0f},
    },
}};

} // namespace

ScenePass::ScenePass(const rhi::Device& device, const ScenePassDesc& desc,
                     const rhi::DescriptorSetLayout& textureLayout, const rhi::DescriptorSetLayout& shadowParamsLayout)
    : device_{device},
      unitKey_{.kind = PipelineKind::UnitTriangle,
               .colorFormat = desc.colorFormat,
               .depthFormat = desc.depthFormat,
               .depthEnabled = desc.depthEnabled},
      indexedKey_{.kind = PipelineKind::IndexedMesh,
                  .colorFormat = desc.colorFormat,
                  .depthFormat = desc.depthFormat,
                  .depthEnabled = desc.depthEnabled} {
    // 셰이더 인터페이스가 파이프라인 기술자와 어긋나면 시작 시점에 명시적으로 실패시킨다.
    if (const auto error = validateSceneVertexShader(desc.vertexShader)) {
        NXT_LOG_ERROR(Renderer, Passes, "scene vertex shader contract violated: {}", *error);
        NXT_ASSERT_MSG(false, "scene vertex shader contract violated");
    }
    if (const auto error = validateSceneFragmentShader(desc.fragmentShader)) {
        NXT_LOG_ERROR(Renderer, Passes, "scene fragment shader contract violated: {}", *error);
        NXT_ASSERT_MSG(false, "scene fragment shader contract violated");
    }

    // 파이프라인 layout이 프레임 공통 uniform layout을 참조하므로 파이프라인보다 먼저 만든다.
    createFrameUniforms();

    const rhi::Shader vertex = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragment = rhi::createShader(device_, desc.fragmentShader);

    // 직접 경로(swapchain 형식)와 offscreen 경로(회피 형식)의 파이프라인을 모두
    // 생성 때 만들어 둔다. record() 중에는 형식별로 캐시에서 고르기만 한다.
    const std::array<rhi::Format, 2> colorFormats{desc.colorFormat, desc.offscreenColorFormat};
    for (std::size_t index = 0; index < colorFormats.size(); ++index) {
        const rhi::Format colorFormat = colorFormats[index];
        if ((colorFormat == rhi::Format::Undefined) ||
            ((index == 1) && (colorFormat == desc.colorFormat))) {
            continue;
        }
        (void)getOrCreatePipeline(keyFor(PipelineKind::UnitTriangle, colorFormat), vertex, fragment, textureLayout,
                                  shadowParamsLayout);
        (void)getOrCreatePipeline(keyFor(PipelineKind::IndexedMesh, colorFormat), vertex, fragment, textureLayout,
                                  shadowParamsLayout);
    }

    // 파이프라인이 모듈을 다 읽었으므로 바로 해제한다.
    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, fragment);

    createUnitTriangle();

    NXT_LOG_DEBUG(Renderer, Passes,
                  "scene pass created: pipelines={} pipelineCreations={} pushConstants={} frameUniformSlots={}",
                  pipelines_.size(), pipelineCreations_, kObjectPushConstantSize, kFrameUniformSlots);
}

ScenePass::~ScenePass() {
    destroy();
}

void ScenePass::destroy() noexcept {
    // GPU가 아직 이 버퍼를 읽고 있을 수 있다. 호출자가 device.waitIdle()을 마친 뒤에
    // 부른다는 계약이다.
    if (vertexBuffer_.buffer.valid()) {
        rhi::destroyBuffer(device_, vertexBuffer_);
        vertexBuffer_ = {};
    }
    for (auto& entry : pipelines_) {
        rhi::GraphicsPipeline& pipeline = entry.second;
        if (pipeline.valid()) {
            rhi::destroyGraphicsPipeline(device_, pipeline);
            pipeline = {};
        }
    }
    pipelines_.clear();

    // set은 pool이 돌려준다. buffer는 set을 모두 버린 뒤에 해제하고, layout은 마지막이다.
    if (frameUniformPool_.valid()) {
        rhi::destroyDescriptorPool(device_, frameUniformPool_);
        frameUniformPool_ = {};
    }
    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        if (frameUniformMapped_[slot] != nullptr) {
            rhi::unmapMemory(device_, frameUniformBuffers_[slot].memory);
            frameUniformMapped_[slot] = nullptr;
        }
        if (frameUniformBuffers_[slot].buffer.valid()) {
            rhi::destroyBuffer(device_, frameUniformBuffers_[slot]);
        }
        frameUniformBuffers_[slot] = {};
    }
    if (frameUniformLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, frameUniformLayout_);
        frameUniformLayout_ = {};
    }
}

std::size_t ScenePass::pipelineCount() const noexcept {
    return pipelines_.size();
}

std::size_t ScenePass::descriptorUpdates() const noexcept {
    return frameSetUpdates_;
}

ScenePassStats ScenePass::lastStats() const noexcept {
    return lastStats_;
}

rhi::GraphicsPipeline ScenePass::getOrCreatePipeline(const PipelineKey& key, const rhi::Shader& vertexShader,
                                                     const rhi::Shader& fragmentShader,
                                                     const rhi::DescriptorSetLayout& textureLayout,
                                                     const rhi::DescriptorSetLayout& shadowParamsLayout) {
    const auto cachedIt = pipelines_.find(key);
    if (cachedIt != pipelines_.end()) {
        return cachedIt->second;
    }

    std::uint32_t vertexStride = 0;
    std::span<const rhi::VertexAttribute> attributes;
    if (key.kind == PipelineKind::UnitTriangle) {
        vertexStride = static_cast<std::uint32_t>(sizeof(MeshVertex));
        attributes = kVertexAttributes;
    } else {
        vertexStride = kCpuVertexStride;
        attributes = kIndexedVertexAttributes;
    }

    const rhi::GraphicsPipeline pipeline =
        createPipeline(vertexShader, fragmentShader, key, vertexStride, attributes, textureLayout, shadowParamsLayout);
    pipelines_.emplace(key, pipeline);
    ++pipelineCreations_;
    return pipeline;
}

const rhi::GraphicsPipeline* ScenePass::findPipeline(const PipelineKey& key) const noexcept {
    const auto it = pipelines_.find(key);
    return (it == pipelines_.end()) ? nullptr : &it->second;
}

rhi::GraphicsPipeline ScenePass::createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                const PipelineKey& key, std::uint32_t vertexStride,
                                                std::span<const rhi::VertexAttribute> attributes,
                                                const rhi::DescriptorSetLayout& textureLayout,
                                                const rhi::DescriptorSetLayout& shadowParamsLayout) const {
    const rhi::VertexLayout vertexLayout{
        .binding = kVertexBinding,
        .stride = vertexStride,
        .attributes = attributes,
    };

    // set 0: 프레임 공통 uniform, set 1: base color 텍스처, set 2: shadow sampling (4-C2)
    const std::array<rhi::DescriptorSetLayout, 3> setLayouts{frameUniformLayout_, textureLayout, shadowParamsLayout};
    const std::array<rhi::PushConstantRange, 1> pushRanges{{rhi::PushConstantRange{
        .stage = rhi::ShaderStage::VertexFragment, .offset = 0, .size = kObjectPushConstantSize}}};

    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = vertexLayout,
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = key.colorFormat,
        .depthFormat = key.depthFormat,
        // 3-C2: 깊이 on/off를 같은 빌드에서 비교한다. 끄면 테스트와 쓰기를 함께
        // 끄고 draw 순서가 앞뒤를 정한다. 부착물은 계속 clear되므로 render pass
        // 구성은 바꾸지 않는다.
        .depth = {.testEnabled = key.depthEnabled, .writeEnabled = key.depthEnabled, .compareOp = rhi::CompareOp::Less},
        .pushConstants = pushRanges,
        .descriptorSetLayouts = setLayouts,
    };

    return rhi::createGraphicsPipeline(device_, desc);
}

void ScenePass::createFrameUniforms() {
    // set 0은 프레임 공통 uniform buffer 하나뿐이다 (frame_uniforms.hpp).
    // 4-B3: 프래그먼트 셰이더도 조명 값을 읽으므로 stage를 VertexFragment로 둔다.
    const std::array<rhi::DescriptorBinding, 1> bindings{rhi::DescriptorBinding{
        .binding = kFrameUniformBinding,
        .type = rhi::DescriptorType::UniformBuffer,
        .stage = rhi::ShaderStage::VertexFragment,
    }};
    frameUniformLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    frameUniformPool_ =
        rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                               .maxSets = static_cast<std::uint32_t>(kFrameUniformSlots),
                                               .uniformBuffers = static_cast<std::uint32_t>(kFrameUniformSlots),
                                           });

    for (std::size_t slot = 0; slot < kFrameUniformSlots; ++slot) {
        frameUniformBuffers_[slot] = rhi::createBuffer(device_, rhi::BufferDesc{
                                                                    .size = kFrameUniformSize,
                                                                    .usage = rhi::BufferUsage::Uniform,
                                                                });
        frameUniformMapped_[slot] = rhi::mapMemory(device_, frameUniformBuffers_[slot].memory, 0, kFrameUniformSize);
        frameUniformSets_[slot] = rhi::allocateDescriptorSet(device_, frameUniformPool_, frameUniformLayout_);
        // set은 buffer와 binding을 한 번만 기록한다. 프레임 중에는 내용만 memcpy한다.
        rhi::updateUniformBuffer(device_, frameUniformSets_[slot], kFrameUniformBinding,
                                 frameUniformBuffers_[slot].buffer, 0, kFrameUniformSize);
        ++frameSetUpdates_;
    }
}

void ScenePass::createUnitTriangle() {
    constexpr std::uint64_t kByteSize = sizeof(kUnitTriangleVertices);

    vertexBuffer_ = rhi::createBuffer(device_, rhi::BufferDesc{
                                                   .size = kByteSize,
                                                   .usage = rhi::BufferUsage::Vertex,
                                               });

    auto* destination = static_cast<MeshVertex*>(rhi::mapMemory(device_, vertexBuffer_.memory, 0, kByteSize));
    std::memcpy(destination, kUnitTriangleVertices.data(), kByteSize);
    rhi::unmapMemory(device_, vertexBuffer_.memory);

    NXT_LOG_DEBUG(Renderer, Passes, "unit triangle uploaded: vertices={}", kUnitTriangleVertexCount);
}

void ScenePass::record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, const FrameContext& context,
                       const ScenePassResources& resources) const {
    lastStats_ = ScenePassStats{};
    const std::size_t pipelineCreationsAtStart = pipelineCreations_;
    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;
    const TextureHandle fallbackTexture = resources.fallbackTexture;

    encoder.beginRenderPass(target);

    const std::span<const WorldObject* const> objects = context.drawList;
    if (!objects.empty()) {
        encoder.setViewport(target.extent);
        encoder.setScissor(target.extent);
    }

    const rhi::GraphicsPipeline* const unitPipeline =
        findPipeline(keyFor(PipelineKind::UnitTriangle, target.colorFormat));
    const rhi::GraphicsPipeline* const indexedPipeline =
        findPipeline(keyFor(PipelineKind::IndexedMesh, target.colorFormat));
    NXT_ASSERT_MSG(unitPipeline != nullptr, "씬 패스의 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "씬 패스의 메시 파이프라인이 없다.");

    // 바인딩을 채우는 1x1 흰색 텍스처이다. 텍스처가 없는 오브젝트는 useTexture=0으로
    // 넘어가므로 이 값은 결과에 쓰이지 않는다.
    const GpuTexture* fallback = textures.find(fallbackTexture);
    NXT_ASSERT_MSG(fallback != nullptr, "텍스처 없는 오브젝트를 위한 fallback 텍스처를 찾지 못했다.");
    const rhi::DescriptorSet fallbackSet = fallback->descriptorSet;

    // 프레임 공통 uniform은 레인 슬롯에 한 번만 쓴다. 슬롯을 다시 쓰는 시점에는 그 레인의
    // 이전 제출이 fence로 끝나 있으므로 in-flight 제출과 경쟁하지 않는다.
    const std::size_t frameSlot = static_cast<std::size_t>(context.frameIndex) % kFrameUniformSlots;
    FrameUniforms frameUniforms = makeFrameUniforms(context);
    frameUniforms.ambient.w = (target.colorFormat != context.colorFormat) ? 1.0f : 0.0f;
    std::memcpy(frameUniformMapped_[frameSlot], &frameUniforms, sizeof(frameUniforms));
    const rhi::DescriptorSet frameSet = frameUniformSets_[frameSlot];

    bool unitPipelineBound = false;
    bool meshPipelineBound = false;
    bool frameSetBound = false;
    bool shadowSetBound = false;
    const GpuMeshEntry* boundEntry = nullptr;
    rhi::DescriptorSet boundSet{};

    for (const WorldObject* object : objects) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);
        const GpuTexture* texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
        const bool textured = texture != nullptr;
        const rhi::DescriptorSet descriptorSet = textured ? texture->descriptorSet : fallbackSet;

        // World 공간은 셰이더가 프레임 공통 viewProjection을 곱한다. Clip 공간 회귀
        // 경로는 이미 clip 좌표이므로 모델 변환만 넘기고 셰이더가 곱하지 않는다.
        const ObjectPushConstants constants{
            .transform = object->model,
            .color = math::Vec4{object->color.x, object->color.y, object->color.z, 1.0f},
            .params = math::Vec4{textured ? 1.0f : 0.0f, object->metallic, object->roughness,
                                 (object->space == ObjectSpace::World) ? kObjectSpaceWorld : kObjectSpaceClip},
        };

        if (entry != nullptr) {
            if (!meshPipelineBound) {
                encoder.setPipeline(*indexedPipeline);
                meshPipelineBound = true;
                unitPipelineBound = false;
                boundEntry = nullptr;
                // pipeline을 바꿨으므로 set 바인딩 캐시를 버린다.
                boundSet = {};
                frameSetBound = false;
                shadowSetBound = false;
            }

            if (!frameSetBound) {
                encoder.bindDescriptorSet(frameSet, kFrameUniformSet);
                frameSetBound = true;
                ++lastStats_.frameSetBinds;
            }

            // 4-C2: 그림자 샘플링 set은 파이프라인당 한 번만 바인딩한다.
            if (!shadowSetBound) {
                encoder.bindDescriptorSet(resources.shadowParamsSet, kShadowParamsSet);
                shadowSetBound = true;
            }

            if (boundEntry != entry) {
                encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
                if (entry->draw.indexed()) {
                    encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
                }
                boundEntry = entry;
            }

            if (boundSet != descriptorSet) {
                encoder.bindDescriptorSet(descriptorSet, kBaseColorTextureSet);
                boundSet = descriptorSet;
                ++lastStats_.materialBinds;
            }

            encoder.pushConstants(rhi::ShaderStage::VertexFragment, std::as_bytes(std::span{&constants, 1}));

            if (entry->draw.indexed()) {
                encoder.drawIndexed(entry->draw.indexCount, 1, entry->draw.firstIndex, entry->draw.vertexOffset, 0);
            } else {
                encoder.draw(entry->draw.vertexCount, 1, entry->draw.firstVertex, 0);
            }
        } else {
            if (!unitPipelineBound) {
                encoder.setPipeline(*unitPipeline);
                encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
                unitPipelineBound = true;
                meshPipelineBound = false;
                boundEntry = nullptr;
                boundSet = {};
                frameSetBound = false;
                shadowSetBound = false;
            }

            if (!frameSetBound) {
                encoder.bindDescriptorSet(frameSet, kFrameUniformSet);
                frameSetBound = true;
                ++lastStats_.frameSetBinds;
            }

            // 4-C2: 그림자 샘플링 set은 파이프라인당 한 번만 바인딩한다.
            if (!shadowSetBound) {
                encoder.bindDescriptorSet(resources.shadowParamsSet, kShadowParamsSet);
                shadowSetBound = true;
            }

            if (boundSet != descriptorSet) {
                encoder.bindDescriptorSet(descriptorSet, kBaseColorTextureSet);
                boundSet = descriptorSet;
                ++lastStats_.materialBinds;
            }

            encoder.pushConstants(rhi::ShaderStage::VertexFragment, std::as_bytes(std::span{&constants, 1}));
            encoder.draw(kUnitTriangleVertexCount, 1, 0, 0);
        }
        ++lastStats_.draws;
    }

    lastStats_.pipelineCreations = pipelineCreations_ - pipelineCreationsAtStart;

    encoder.endRenderPass();
}

std::size_t ScenePass::declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                               std::optional<ResourceRef> shadowMap, PassCallback callback) const {
    std::vector<ResourceAccess> reads;
    if (shadowMap.has_value()) {
        reads.push_back(ResourceAccess{
            .resource = *shadowMap,
            .usage = ResourceUsage::Sampled,
        });
    }

    return graph.addPass(PassDesc{
        .name = "scene",
        .reads = std::move(reads),
        .writes =
            {
                ResourceAccess{
                    .resource = colorAttachment,
                    .usage = ResourceUsage::ColorAttachment,
                },
                ResourceAccess{
                    .resource = depthAttachment,
                    .usage = ResourceUsage::DepthWrite,
                },
            },
        .callback = std::move(callback),
    });
}

} // namespace nxt::renderer
