#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/mesh/mesh.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/scene/object_push_constants.hpp>
#include <nxt/renderer/passes/scene/scene_pass.hpp>
#include <nxt/renderer/passes/scene/scene_pass_internal.hpp>
#include <nxt/renderer/passes/scene/scene_shader_contract.hpp>
#include <nxt/renderer/shadow/shadow_params.hpp>
#include <span>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

using namespace scene_pass_internal;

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

constexpr std::array<rhi::VertexAttribute, 5> kInstanceAttributes{{
    {.location = 3, .offset = 0, .format = rhi::Format::R32G32B32A32Sfloat, .binding = kInstanceBinding},
    {.location = 4, .offset = 16, .format = rhi::Format::R32G32B32A32Sfloat, .binding = kInstanceBinding},
    {.location = 5, .offset = 32, .format = rhi::Format::R32G32B32A32Sfloat, .binding = kInstanceBinding},
    {.location = 6, .offset = 48, .format = rhi::Format::R32G32B32A32Sfloat, .binding = kInstanceBinding},
    {.location = 7, .offset = 64, .format = rhi::Format::R32G32B32A32Sfloat, .binding = kInstanceBinding},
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
                     const rhi::DescriptorSetLayout& textureLayout, const rhi::DescriptorSetLayout& shadowParamsLayout,
                     const rhi::DescriptorSetLayout& postProcessLayout,
                     const rhi::DescriptorSetLayout& objectRecordLayout, const rhi::DescriptorSetLayout& iblLayout)
    : device_{device},
      bindless_{desc.bindless},
      baseKey_{.kind = PipelineKind::UnitTriangle,
               .colorFormat = desc.colorFormat,
               .depthFormat = desc.depthFormat,
               .depthEnabled = desc.depthEnabled} {
    postProcessLayout_ = postProcessLayout;
    objectRecordLayout_ = objectRecordLayout;
    iblLayout_ = iblLayout;

    // 셰이더 인터페이스가 파이프라인 기술자와 어긋나면 시작 시점에 명시적으로 실패시킨다.
    if (const auto error = validateSceneVertexShader(desc.vertexShader, false, bindless_)) {
        NXT_LOG_ERROR(Renderer, Passes, "scene vertex shader contract violated: {}", *error);
        NXT_ASSERT_MSG(false, "scene vertex shader contract violated");
    }
    if (!desc.instancedVertexShader.empty()) {
        if (const auto error = validateSceneVertexShader(desc.instancedVertexShader, true, bindless_)) {
            NXT_LOG_ERROR(Renderer, Passes, "instanced scene vertex shader contract violated: {}", *error);
            NXT_ASSERT_MSG(false, "instanced scene vertex shader contract violated");
        }
    }
    if (const auto error = validateSceneFragmentShader(desc.fragmentShader, bindless_, false, true)) {
        NXT_LOG_ERROR(Renderer, Passes, "scene fragment shader contract violated: {}", *error);
        NXT_ASSERT_MSG(false, "scene fragment shader contract violated");
    }
    if (!desc.indirectVertexShader.empty()) {
        if (const auto error = validateSceneVertexShader(desc.indirectVertexShader, false, bindless_, true)) {
            NXT_LOG_ERROR(Renderer, Passes, "indirect scene vertex shader contract violated: {}", *error);
            NXT_ASSERT_MSG(false, "indirect scene vertex shader contract violated");
        }
    }
    if (!desc.indirectFragmentShader.empty()) {
        if (const auto error = validateSceneFragmentShader(desc.indirectFragmentShader, bindless_, true, true)) {
            NXT_LOG_ERROR(Renderer, Passes, "indirect scene fragment shader contract violated: {}", *error);
            NXT_ASSERT_MSG(false, "indirect scene fragment shader contract violated");
        }
    }

    // 파이프라인 layout이 프레임 공통 uniform layout을 참조하므로 파이프라인보다 먼저 만든다.
    createFrameUniforms();

    const rhi::Shader vertex = rhi::createShader(device_, desc.vertexShader);
    const rhi::Shader fragment = rhi::createShader(device_, desc.fragmentShader);
    const bool hasInstanced = !desc.instancedVertexShader.empty();
    rhi::Shader instancedVertex{};
    if (hasInstanced) {
        instancedVertex = rhi::createShader(device_, desc.instancedVertexShader);
    }
    const bool hasIndirect = !desc.indirectVertexShader.empty() && !desc.indirectFragmentShader.empty();
    rhi::Shader indirectVertex{};
    rhi::Shader indirectFragment{};
    if (hasIndirect) {
        indirectVertex = rhi::createShader(device_, desc.indirectVertexShader);
        indirectFragment = rhi::createShader(device_, desc.indirectFragmentShader);
    }

    // 직접 경로(swapchain 형식)와 offscreen 경로(회피 형식)의 파이프라인을 모두
    // 생성 때 만들어 둔다. record() 중에는 형식별로 캐시에서 고르기만 한다.
    const std::array<rhi::Format, 2> colorFormats{desc.colorFormat, desc.offscreenColorFormat};
    for (std::size_t index = 0; index < colorFormats.size(); ++index) {
        const rhi::Format colorFormat = colorFormats[index];
        if ((colorFormat == rhi::Format::Undefined) || ((index == 1) && (colorFormat == desc.colorFormat))) {
            continue;
        }
        (void)getOrCreatePipeline(keyFor(PipelineKind::UnitTriangle, colorFormat), vertex, fragment, textureLayout,
                                  shadowParamsLayout);
        (void)getOrCreatePipeline(keyFor(PipelineKind::IndexedMesh, colorFormat), vertex, fragment, textureLayout,
                                  shadowParamsLayout);

        if (hasInstanced) {
            (void)getOrCreatePipeline(keyFor(PipelineKind::InstancedUnitTriangle, colorFormat), instancedVertex,
                                      fragment, textureLayout, shadowParamsLayout);
            (void)getOrCreatePipeline(keyFor(PipelineKind::InstancedIndexedMesh, colorFormat), instancedVertex,
                                      fragment, textureLayout, shadowParamsLayout);
        }
        if (hasIndirect) {
            (void)getOrCreatePipeline(keyFor(PipelineKind::MultiIndirectUnitTriangle, colorFormat), indirectVertex,
                                      indirectFragment, textureLayout, shadowParamsLayout);
            (void)getOrCreatePipeline(keyFor(PipelineKind::MultiIndirectIndexedMesh, colorFormat), indirectVertex,
                                      indirectFragment, textureLayout, shadowParamsLayout);
        }
    }

    // 파이프라인이 모듈을 다 읽었으므로 바로 해제한다.
    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, fragment);
    if (hasInstanced) {
        rhi::destroyShader(device_, instancedVertex);
    }
    if (hasIndirect) {
        rhi::destroyShader(device_, indirectVertex);
        rhi::destroyShader(device_, indirectFragment);
    }

    createUnitTriangle();

    NXT_LOG_DEBUG(Renderer, Passes,
                  "scene pass created: pipelines={} pipelineCreations={} bindless={} pushConstants={} "
                  "frameUniformSlots={}",
                  pipelines_.size(), pipelineCreations_, bindless_ ? "on" : "off",
                  bindless_ ? kObjectPushConstantSize : kPerTextureObjectPushConstantSize, kFrameUniformSlots);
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

    const bool instanced =
        (key.kind == PipelineKind::InstancedUnitTriangle) || (key.kind == PipelineKind::InstancedIndexedMesh);
    const bool indexed = (key.kind == PipelineKind::IndexedMesh) || (key.kind == PipelineKind::InstancedIndexedMesh) ||
                         (key.kind == PipelineKind::MultiIndirectIndexedMesh);

    std::uint32_t vertexStride = indexed ? kCpuVertexStride : static_cast<std::uint32_t>(sizeof(MeshVertex));
    std::span<const rhi::VertexAttribute> baseAttribute;
    if (indexed) {
        baseAttribute = kIndexedVertexAttributes;
    } else {
        baseAttribute = kVertexAttributes;
    }

    rhi::GraphicsPipeline pipeline{};
    if (!instanced) {
        const std::array<rhi::VertexBufferBinding, 1> bindings{{
            {.binding = kVertexBinding, .stride = vertexStride, .inputRate = rhi::VertexInputRate::Vertex},
        }};
        const rhi::VertexLayout vertexLayout{.bindings = bindings, .attributes = baseAttribute};
        pipeline = createPipeline(vertexShader, fragmentShader, key, vertexLayout, textureLayout, shadowParamsLayout);
    } else {
        const std::array<rhi::VertexBufferBinding, 2> bindings{{{
                                                                    .binding = kVertexBinding,
                                                                    .stride = vertexStride,
                                                                    .inputRate = rhi::VertexInputRate::Vertex,
                                                                },
                                                                {
                                                                    .binding = kInstanceBinding,
                                                                    .stride = kInstanceUploadStride,
                                                                    .inputRate = rhi::VertexInputRate::Instance,
                                                                }}};

        std::array<rhi::VertexAttribute, 8> attributes{};
        std::copy(baseAttribute.begin(), baseAttribute.end(), attributes.begin());
        std::copy(kInstanceAttributes.begin(), kInstanceAttributes.end(),
                  attributes.begin() + static_cast<std::ptrdiff_t>(baseAttribute.size()));

        const rhi::VertexLayout vertexLayout{.bindings = bindings, .attributes = attributes};
        pipeline = createPipeline(vertexShader, fragmentShader, key, vertexLayout, textureLayout, shadowParamsLayout);
    }

    pipelines_.emplace(key, pipeline);
    ++pipelineCreations_;
    return pipeline;
}

const rhi::GraphicsPipeline* ScenePass::findPipeline(const PipelineKey& key) const noexcept {
    const auto it = pipelines_.find(key);
    return (it == pipelines_.end()) ? nullptr : &it->second;
}

rhi::GraphicsPipeline ScenePass::createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                const PipelineKey& key, const rhi::VertexLayout& vertexLayout,
                                                const rhi::DescriptorSetLayout& textureLayout,
                                                const rhi::DescriptorSetLayout& shadowParamsLayout) const {
    // set 0: 프레임 공통 uniform, set 1: base color 텍스처, set 2: shadow sampling (4-C2),
    // set 3: compute 후처리 gain (5-C3), set 4: 다중 간접 draw 오브젝트 레코드 (5-C5),
    // set 5: IBL 환경 샘플러 (5-D1)
    const bool multiIndirect =
        (key.kind == PipelineKind::MultiIndirectUnitTriangle) || (key.kind == PipelineKind::MultiIndirectIndexedMesh);
    const std::array<rhi::DescriptorSetLayout, 6> setLayouts{
        frameUniformLayout_, textureLayout, shadowParamsLayout, postProcessLayout_, objectRecordLayout_, iblLayout_};
    const std::span<const rhi::DescriptorSetLayout> setLayoutSpan{setLayouts.data(), 6u};
    const std::uint32_t pushConstantSize =
        multiIndirect ? kIndirectDrawPushConstantSize
                      : (bindless_ ? kObjectPushConstantSize : kPerTextureObjectPushConstantSize);
    const rhi::ShaderStage pushStage = multiIndirect ? rhi::ShaderStage::Vertex : rhi::ShaderStage::VertexFragment;
    const std::array<rhi::PushConstantRange, 1> pushRanges{
        {rhi::PushConstantRange{.stage = pushStage, .offset = 0, .size = pushConstantSize}}};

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
        .descriptorSetLayouts = setLayoutSpan,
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

std::size_t ScenePass::declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                               std::optional<ResourceRef> shadowMap, std::optional<ResourceRef> postProcessOutput,
                               std::optional<SceneIblReads> iblReads, PassCallback callback) const {
    std::vector<ResourceAccess> reads;
    if (shadowMap.has_value()) {
        reads.push_back(ResourceAccess{
            .resource = *shadowMap,
            .usage = ResourceUsage::Sampled,
        });
    }
    if (postProcessOutput.has_value()) {
        reads.push_back(ResourceAccess{
            .resource = *postProcessOutput,
            .usage = ResourceUsage::Sampled,
        });
    }
    // 5-D3: main 패스가 IBL 세 이미지를 sampled로 읽는다. GPU IBL 생산 패스가
    // 이번 프레임에 기록되든 이전 프레임에 기록됐든 읽기 선언으로 순서·배리어를 보장받는다.
    if (iblReads.has_value() && iblReads->valid()) {
        reads.push_back(ResourceAccess{
            .resource = iblReads->irradiance,
            .usage = ResourceUsage::Sampled,
        });
        reads.push_back(ResourceAccess{
            .resource = iblReads->prefiltered,
            .usage = ResourceUsage::Sampled,
        });
        reads.push_back(ResourceAccess{
            .resource = iblReads->brdfLut,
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
