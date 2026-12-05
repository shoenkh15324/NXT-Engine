#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/mat4.hpp>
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
 */
constexpr std::array<rhi::VertexAttribute, 1> kVertexAttributes{{
    {.location = 0,
     .offset = static_cast<std::uint32_t>(offsetof(MeshVertex, position)),
     .format = rhi::Format::R32G32B32Sfloat},
}};

/**
 * @brief 업로드 메시(CpuVertex)를 셰이더의 location 0에 잇는 배치이다.
 *
 * CpuVertex는 position(float3) 뒤에 texCoord(float2)가 오므로 stride는 20이고
 * position 오프셋은 0이다. 2-A4의 셰이더는 position만 읽는다.
 */
constexpr std::array<rhi::VertexAttribute, 1> kIndexedVertexAttributes{{
    {.location = 0, .offset = 0, .format = rhi::Format::R32G32B32Sfloat},
}};

/// @brief 모든 오브젝트가 공유하는 단위 삼각형 정점이다.
constexpr std::array<MeshVertex, 3> kUnitTriangleVertices{{
    {.position = {-0.5f, -0.5f, 0.0f}, .color = {1.0f, 1.0f, 1.0f}},
    {.position = {0.5f, -0.5f, 0.0f}, .color = {1.0f, 1.0f, 1.0f}},
    {.position = {0.0f, 0.5f, 0.0f}, .color = {1.0f, 1.0f, 1.0f}},
}};

/// @brief triangle.vert의 push constant 블록과 같은 배치이다.
struct TrianglePushConstants {
    math::Mat4 transform;
    float color[4];
};

static_assert(sizeof(math::Mat4) == 64, "Mat4는 64바이트여야 한다.");
static_assert(sizeof(TrianglePushConstants) == 80, "push constant는 80바이트여야 한다.");

constexpr std::uint32_t kPushConstantSize = static_cast<std::uint32_t>(sizeof(TrianglePushConstants));

} // namespace

TrianglePass::TrianglePass(const rhi::Device& device, rhi::Format colorFormat, rhi::Format depthFormat,
                           std::span<const std::uint32_t> vertexShader, std::span<const std::uint32_t> fragmentShader)
    : device_{device} {
    const rhi::Shader vertex = rhi::createShader(device_, vertexShader);
    const rhi::Shader fragment = rhi::createShader(device_, fragmentShader);

    pipeline_ = createPipeline(vertex, fragment, colorFormat, depthFormat,
                               static_cast<std::uint32_t>(sizeof(MeshVertex)), kVertexAttributes);
    indexedPipeline_ =
        createPipeline(vertex, fragment, colorFormat, depthFormat, kCpuVertexStride, kIndexedVertexAttributes);

    // 파이프라인이 모듈을 다 읽었으므로 바로 해제한다.
    rhi::destroyShader(device_, vertex);
    rhi::destroyShader(device_, fragment);

    createUnitTriangle();

    NXT_LOG_DEBUG(Renderer, Passes, "triangle pass created: pipeline={:#x} indexedPipeline={:#x} pushConstants={}",
                  pipeline_.value(), indexedPipeline_.value(), kPushConstantSize);
}

TrianglePass::~TrianglePass() {
    // GPU가 아직 이 버퍼를 읽고 있을 수 있다. 호출자가 device.waitIdle()을 마친 뒤에
    // 부른다는 계약이다 (frame.md §9).
    if (vertexBuffer_.buffer.valid()) {
        rhi::destroyBuffer(device_, vertexBuffer_);
    }
    if (indexedPipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, indexedPipeline_);
    }
    if (pipeline_.valid()) {
        rhi::destroyGraphicsPipeline(device_, pipeline_);
    }
}

rhi::GraphicsPipeline TrianglePass::createPipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                                   rhi::Format colorFormat, rhi::Format depthFormat,
                                                   std::uint32_t vertexStride,
                                                   std::span<const rhi::VertexAttribute> attributes) const {
    const rhi::VertexLayout vertexLayout{
        .binding = kVertexBinding,
        .stride = vertexStride,
        .attributes = attributes,
    };

    const rhi::GraphicsPipelineDesc desc{
        .vertexShader = vertexShader,
        .fragmentShader = fragmentShader,
        .vertexLayout = vertexLayout,
        .rasterizer = {.cullMode = rhi::CullMode::None, .frontFace = rhi::FrontFace::CounterClockwise},
        .colorFormat = colorFormat,
        .depthFormat = depthFormat,
        .depth = {.testEnabled = true, .writeEnabled = true, .compareOp = rhi::CompareOp::Less},
        .pushConstants = {.stage = rhi::ShaderStage::Vertex, .offset = 0, .size = kPushConstantSize},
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
                          std::span<const WorldObject* const> objects, const math::Mat4& viewProjection,
                          const MeshRegistry& meshes) const {
    encoder.beginRenderPass(target);

    if (!objects.empty()) {
        encoder.setViewport(target.extent);
        encoder.setScissor(target.extent);
    }

    bool unitPipelineBound = false;
    bool meshPipelineBound = false;
    const GpuMeshEntry* boundEntry = nullptr;

    for (const WorldObject* object : objects) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);

        const math::Mat4 transform =
            (object->space == ObjectSpace::World ? (viewProjection * object->transform) : object->transform);

        const TrianglePushConstants constants{
            .transform = transform,
            .color = {object->color.x, object->color.y, object->color.z, 1.0f},
        };

        if (entry != nullptr) {
            if (!meshPipelineBound) {
                encoder.setPipeline(indexedPipeline_);
                meshPipelineBound = true;
                unitPipelineBound = false;
                boundEntry = nullptr;
            }

            if (boundEntry != entry) {
                encoder.setVertexBuffer(kVertexBinding, entry->mesh.vertexBuffer.buffer);
                if (entry->draw.indexed()) {
                    encoder.setIndexBuffer(entry->mesh.indexBuffer.buffer, 0, rhi::IndexType::U32);
                }
                boundEntry = entry;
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
                unitPipelineBound = true;
                meshPipelineBound = false;
                boundEntry = nullptr;
            }

            encoder.pushConstants(rhi::ShaderStage::Vertex, std::as_bytes(std::span{&constants, 1}));
            encoder.draw(kUnitTriangleVertexCount, 1, 0, 0);
        }
    }

    encoder.endRenderPass();
}

} // namespace nxt::renderer
