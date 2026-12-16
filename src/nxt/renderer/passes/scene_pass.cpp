#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/mesh/mesh.hpp>
#include <nxt/renderer/passes/object_push_constants.hpp>
#include <nxt/renderer/passes/scene_pass.hpp>
#include <nxt/renderer/passes/scene_shader_contract.hpp>
#include <span>
#include <utility>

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
                     const rhi::DescriptorSetLayout& textureLayout)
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

    const rhi::Shader vertex = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragment = rhi::createShader(device_, desc.fragmentShader);

    (void)getOrCreatePipeline(unitKey_, vertex, fragment, textureLayout);
    (void)getOrCreatePipeline(indexedKey_, vertex, fragment, textureLayout);

    // 파이프라인이 모듈을 다 읽었으므로 바로 해제한다.
    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, fragment);

    createUnitTriangle();

    NXT_LOG_DEBUG(Renderer, Passes, "scene pass created: pipelines={} pushConstants={}", pipelines_.size(),
                  kObjectPushConstantSize);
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
}

std::size_t ScenePass::pipelineCount() const noexcept {
    return pipelines_.size();
}

rhi::GraphicsPipeline ScenePass::getOrCreatePipeline(const PipelineKey& key, const rhi::Shader& vertexShader,
                                                     const rhi::Shader& fragmentShader,
                                                     const rhi::DescriptorSetLayout& textureLayout) {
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
        createPipeline(vertexShader, fragmentShader, key, vertexStride, attributes, textureLayout);
    pipelines_.emplace(key, pipeline);
    return pipeline;
}

const rhi::GraphicsPipeline* ScenePass::findPipeline(const PipelineKey& key) const noexcept {
    const auto it = pipelines_.find(key);
    return (it == pipelines_.end()) ? nullptr : &it->second;
}

rhi::GraphicsPipeline ScenePass::createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                const PipelineKey& key, std::uint32_t vertexStride,
                                                std::span<const rhi::VertexAttribute> attributes,
                                                const rhi::DescriptorSetLayout& textureLayout) const {
    const rhi::VertexLayout vertexLayout{
        .binding = kVertexBinding,
        .stride = vertexStride,
        .attributes = attributes,
    };

    // set 0은 base color 텍스처 하나뿐이다. World 변환은 push constant의 uMVP로
    // 넘어가므로 프레임 공통 view/projection uniform set은 쓰지 않는다.
    const std::array<rhi::DescriptorSetLayout, 1> setLayouts{textureLayout};
    const std::array<rhi::PushConstantRange, 1> pushRanges{
        {rhi::PushConstantRange{.stage = rhi::ShaderStage::Vertex, .offset = 0, .size = kObjectPushConstantSize}}};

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
    const MeshRegistry& meshes = resources.meshes;
    const TextureRegistry& textures = resources.textures;
    const TextureHandle fallbackTexture = resources.fallbackTexture;

    encoder.beginRenderPass(target);

    const std::span<const WorldObject* const> objects = context.drawList;
    if (!objects.empty()) {
        encoder.setViewport(target.extent);
        encoder.setScissor(target.extent);
    }

    const rhi::GraphicsPipeline* const unitPipeline = findPipeline(unitKey_);
    const rhi::GraphicsPipeline* const indexedPipeline = findPipeline(indexedKey_);
    NXT_ASSERT_MSG(unitPipeline != nullptr, "씬 패스의 단위 삼각형 파이프라인이 없다.");
    NXT_ASSERT_MSG(indexedPipeline != nullptr, "씬 패스의 메시 파이프라인이 없다.");

    // 바인딩을 채우는 1x1 흰색 텍스처이다. 텍스처가 없는 오브젝트는 useTexture=0으로
    // 넘어가므로 이 값은 결과에 쓰이지 않는다.
    const GpuTexture* fallback = textures.find(fallbackTexture);
    NXT_ASSERT_MSG(fallback != nullptr, "텍스처 없는 오브젝트를 위한 fallback 텍스처를 찾지 못했다.");
    const rhi::DescriptorSet fallbackSet = fallback->descriptorSet;

    // MVP는 Projection × View × Model 순서다. 프레임 공통인 Projection × View를
    // 한 번만 곱하고, draw마다 모델 행렬을 곱해 push constant로 넘긴다.
    const math::Mat4 viewProjection = context.projection * context.view;

    bool unitPipelineBound = false;
    bool meshPipelineBound = false;
    const GpuMeshEntry* boundEntry = nullptr;
    rhi::DescriptorSet boundSet{};

    for (const WorldObject* object : objects) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);
        const GpuTexture* texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
        const bool textured = texture != nullptr;
        const rhi::DescriptorSet descriptorSet = textured ? texture->descriptorSet : fallbackSet;

        // World 공간은 Projection x View x Model을 미리 곱해 넘긴다. Clip 공간
        // 회귀 경로는 기존 transform을 그대로 MVP 자리에넣어 셰이더 분기를 없앤다.
        const math::Mat4 objectMvp =
            (object->space == ObjectSpace::World) ? (viewProjection * object->model) : object->model;

        const ObjectPushConstants constants{
            .mvp = objectMvp,
            .color = {object->color.x, object->color.y, object->color.z},
            .params = {textured ? 1.0f : 0.0f, object->metallic, object->roughness, 0.0f},
        };

        if (entry != nullptr) {
            if (!meshPipelineBound) {
                encoder.setPipeline(*indexedPipeline);
                meshPipelineBound = true;
                unitPipelineBound = false;
                boundEntry = nullptr;
                // pipeline을 바꿨으므로 set 바인딩 캐시를 버린다.
                boundSet = {};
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
            }

            encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&constants, 1}));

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
            }

            if (boundSet != descriptorSet) {
                encoder.bindDescriptorSet(descriptorSet, kBaseColorTextureSet);
                boundSet = descriptorSet;
            }

            encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&constants, 1}));
            encoder.draw(kUnitTriangleVertexCount, 1, 0, 0);
        }
    }

    encoder.endRenderPass();
}

std::size_t ScenePass::declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                               PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "scene",
        .reads = {},
        .writes =
            {
                ResourceAccess{.resource = colorAttachment, .usage = ResourceUsage::ColorAttachment},
                ResourceAccess{.resource = depthAttachment, .usage = ResourceUsage::DepthWrite},
            },
        .callback = std::move(callback),
    });
}

} // namespace nxt::renderer
