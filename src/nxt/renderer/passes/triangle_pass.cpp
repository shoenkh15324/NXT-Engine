#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <nxt/renderer/passes/triangle_pass.hpp>
#include <span>

namespace nxt::renderer {

namespace {

/// @brief 정점 버퍼를 묶는 번호이다. 지금은 버퍼 하나만 쓴다.
constexpr std::uint32_t kVertexBinding = 0;

/// @brief 단위 삼각형의 정점 수이다. draw마다 이 수만큼 그린다.
constexpr std::uint32_t kUnitTriangleVertexCount = 3;

/**
 * @brief MeshVertex를 셰이더의 location에 잇는 배치이다.
 *
 * 2-B3은 UV를 location 1로 연결한다. 단위 삼각형은 텍스처를 쓰지 않지만
 * 셰이더가 location 1을 정적으로 읽으므로 입력이 있어야 한다.
 */
constexpr std::array<rhi::VertexAttribute, 2> kVertexAttributes{{
    {.location = 0,
     .offset = static_cast<std::uint32_t>(offsetof(MeshVertex, position)),
     .format = rhi::Format::R32G32B32Sfloat},
    {.location = 1,
     .offset = static_cast<std::uint32_t>(offsetof(MeshVertex, texCoord)),
     .format = rhi::Format::R32G32Sfloat},
}};

/**
 * @brief 업로드 메시(CpuVertex)를 셰이더에 잇는 배치이다.
 *
 * CpuVertex는 position(float3) 뒤에 texCoord(float2)가 오므로 stride는 20이고
 * UV 오프셋은 12다.
 */
constexpr std::array<rhi::VertexAttribute, 2> kIndexedVertexAttributes{{
    {.location = 0, .offset = 0, .format = rhi::Format::R32G32B32Sfloat},
    {.location = 1, .offset = 12, .format = rhi::Format::R32G32Sfloat},
}};

/// @brief 모든 오브젝트가 공유하는 단위 삼각형 정점이다.
constexpr std::array<MeshVertex, 3> kUnitTriangleVertices{{
    {.position = {-0.5f, -0.5f, 0.0f}, .color = {1.0f, 1.0f, 1.0f}, .texCoord = {0.0f, 1.0f}},
    {.position = {0.5f, -0.5f, 0.0f}, .color = {1.0f, 1.0f, 1.0f}, .texCoord = {1.0f, 1.0f}},
    {.position = {0.0f, 0.5f, 0.0f}, .color = {1.0f, 1.0f, 1.0f}, .texCoord = {0.5f, 0.0f}},
}};

/// @brief triangle.vert의 push constant 블록과 같은 배치이다.
struct TrianglePushConstants {
    math::Mat4 transform;

    /// @brief base color factor이다. 텍스처가 있으면 곱해진다.
    float color[4];

    /// @brief x는 텍스처 사용, y는 월드 공간 여부이다. z·w는 예약이다.
    float params[4];
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(sizeof(TrianglePushConstants) == 96, "push constant는 96바이트여야 한다.");

constexpr std::uint32_t kPushConstantSize = static_cast<std::uint32_t>(sizeof(TrianglePushConstants));

} // namespace

TrianglePass::TrianglePass(const rhi::Device& device, rhi::Format colorFormat, rhi::Format depthFormat,
                           std::span<const std::uint32_t> vertexShader, std::span<const std::uint32_t> fragmentShader,
                           const rhi::DescriptorSetLayout& textureLayout,
                           const rhi::DescriptorSetLayout& frameUniformLayout)
    : device_{device} {
    const rhi::Shader vertex = rhi::createShader(device_, vertexShader);
    const rhi::Shader fragment = rhi::createShader(device_, fragmentShader);

    pipeline_ =
        createPipeline(vertex, fragment, colorFormat, depthFormat, static_cast<std::uint32_t>(sizeof(MeshVertex)),
                       kVertexAttributes, textureLayout, frameUniformLayout);
    indexedPipeline_ = createPipeline(vertex, fragment, colorFormat, depthFormat, kCpuVertexStride,
                                      kIndexedVertexAttributes, textureLayout, frameUniformLayout);

    // 파이프라인이 모듈을 다 읽었으므로 바로 해제한다.
    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, fragment);

    createUnitTriangle();

    NXT_LOG_DEBUG(Renderer, Passes, "triangle pass created: pipeline={:#x} indexedPipeline={:#x} pushConstants={}",
                  pipeline_.value(), indexedPipeline_.value(), kPushConstantSize);
}

TrianglePass::~TrianglePass() {
    destroy();
}

void TrianglePass::destroy() noexcept {
    // GPU가 아직 이 버퍼를 읽고 있을 수 있다. 호출자가 device.waitIdle()을 마친 뒤에
    // 부른다는 계약이다 (frame.md §9).
    if (vertexBuffer_.buffer.valid()) {
        rhi::destroyBuffer(device_, vertexBuffer_);
        vertexBuffer_ = {};
    }
    if (indexedPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, indexedPipeline_);
        indexedPipeline_ = {};
    }
    if (pipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, pipeline_);
        pipeline_ = {};
    }
}

rhi::GraphicsPipeline TrianglePass::createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                   rhi::Format colorFormat, rhi::Format depthFormat,
                                                   std::uint32_t vertexStride,
                                                   std::span<const rhi::VertexAttribute> attributes,
                                                   const rhi::DescriptorSetLayout& textureLayout,
                                                   const rhi::DescriptorSetLayout& frameUniformLayout) const {
    const rhi::VertexLayout vertexLayout{
        .binding = kVertexBinding,
        .stride = vertexStride,
        .attributes = attributes,
    };

    // 두 파이프라인이 같은 set layout 하나를 쓴다. 그래서 set 0은 pipeline을
    // 바꿔도 계속 호환되고, draw 사이에 다시 묶지 않아도 된다.
    const std::array<rhi::DescriptorSetLayout, 2> setLayouts{textureLayout, frameUniformLayout};

    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = vertexLayout,
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = colorFormat,
        .depthFormat = depthFormat,
        .depth = {.testEnabled = true, .writeEnabled = true, .compareOp = rhi::CompareOp::Less},
        .pushConstants = {.stage = rhi::ShaderStage::Vertex, .offset = 0, .size = kPushConstantSize},
        .descriptorSetLayouts = setLayouts,
    };

    return rhi::createGraphicsPipeline(device_, desc);
}

void TrianglePass::createUnitTriangle() {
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

void TrianglePass::record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target,
                          std::span<const WorldObject* const> objects, const rhi::DescriptorSet& frameUniformSet,
                          const MeshRegistry& meshes, const TextureRegistry& textures,
                          TextureHandle fallbackTexture) const {
    encoder.beginRenderPass(target);

    if (!objects.empty()) {
        encoder.setViewport(target.extent);
        encoder.setScissor(target.extent);
    }

    // 바인딩을 채우는 1x1 흰색 텍스처이다. 텍스처가 없는 오브젝트는 useTexture=0으로
    // 넘어가므로 이 값은 결과에 쓰이지 않는다.
    const GpuTexture* fallback = textures.find(fallbackTexture);
    NXT_ASSERT_MSG(fallback != nullptr, "텍스처 없는 오브젝트를 위한 fallback 텍스처를 찾지 못했다.");
    const rhi::DescriptorSet fallbackSet = fallback->descriptorSet;

    bool unitPipelineBound = false;
    bool meshPipelineBound = false;
    const GpuMeshEntry* boundEntry = nullptr;
    rhi::DescriptorSet boundSet{};

    for (const WorldObject* object : objects) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);
        const GpuTexture* texture = object->texture.valid() ? textures.find(object->texture) : nullptr;
        const bool textured = texture != nullptr;
        const rhi::DescriptorSet descriptorSet = textured ? texture->descriptorSet : fallbackSet;

        // 월드 공간 오브젝트만 셰이더에서 uProjection * uView를 적용한다.
        // Clip 공간 회귀 경로는 기존처럼 transform만 쓴다 (parmas.y = 0).
        const bool worldSpace = object->space == ObjectSpace::World;

        const TrianglePushConstants constants{
            .transform = object->transform,
            .color = {object->color.x, object->color.y, object->color.z, 1.0f},
            .params = {textured ? 1.0f : 0.0f, worldSpace ? 1.0f : 0.0f, 0.0f, 0.0f},
        };

        if (entry != nullptr) {
            if (!meshPipelineBound) {
                encoder.setPipeline(indexedPipeline_);
                encoder.bindDescriptorSet(frameUniformSet, kFrameUniformSet);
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
                encoder.setPipeline(pipeline_);
                encoder.setVertexBuffer(kVertexBinding, vertexBuffer_.buffer);
                encoder.bindDescriptorSet(frameUniformSet, kFrameUniformSet);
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

} // namespace nxt::renderer
