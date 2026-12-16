#include <cstring>
#include <limits>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

bool checkedMul(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if ((a != 0) && (b > std::numeric_limits<std::uint64_t>::max() / a)) {
        return false;
    }
    out = a * b;
    return true;
}

bool checkedAdd(std::uint64_t a, std::uint64_t b, std::uint64_t& out) noexcept {
    if (a > std::numeric_limits<std::uint64_t>::max() - b) {
        return false;
    }
    out = a + b;
    return true;
}

/// @brief vkCmdCopyBuffer가 요구하는 offset·size 정렬이다.
constexpr std::uint64_t kCopyAlignment = 4;

} // namespace

MeshUploadPlan planMeshUpload(const MeshUploadData& data, std::uint64_t byteLimit) {
    MeshUploadPlan plan;

    if (data.vertexStride == 0) {
        plan.error = MeshUploadError::InvalidStride;
        return plan;
    }
    if ((data.vertexStride % kCopyAlignment) != 0) {
        plan.error = MeshUploadError::InvalidStride;
        return plan;
    }
    if (data.vertices.empty()) {
        plan.error = MeshUploadError::EmptyVertices;
        return plan;
    }
    if ((data.vertices.size() % data.vertexStride) != 0) {
        plan.error = MeshUploadError::VertexSizeMismatch;
        return plan;
    }

    const std::uint64_t vertexCount = data.vertices.size() / data.vertexStride;
    if (vertexCount > std::numeric_limits<std::uint32_t>::max()) {
        plan.error = MeshUploadError::SizeOverflow;
        return plan;
    }

    std::uint64_t vertexBytes = 0;
    if (!checkedMul(vertexCount, data.vertexStride, vertexBytes)) {
        plan.error = MeshUploadError::SizeOverflow;
        return plan;
    }

    std::uint64_t indexBytes = 0;
    if (!data.indices.empty()) {
        if (data.indices.size() > std::numeric_limits<std::uint32_t>::max()) {
            plan.error = MeshUploadError::SizeOverflow;
            return plan;
        }
        if (!checkedMul(data.indices.size(), sizeof(std::uint32_t), indexBytes)) {
            plan.error = MeshUploadError::SizeOverflow;
            return plan;
        }
    }

    std::uint64_t stagingBytes = 0;
    if (!checkedAdd(vertexBytes, indexBytes, stagingBytes)) {
        plan.error = MeshUploadError::SizeOverflow;
        return plan;
    }

    // 정점 영역이 4바이트 정렬이어야 인덱스 오프셋도 정렬된다.
    if ((vertexBytes % kCopyAlignment) != 0) {
        plan.error = MeshUploadError::InvalidStride;
        return plan;
    }
    if (stagingBytes > byteLimit) {
        plan.error = MeshUploadError::ByteLimitExceeded;
        return plan;
    }

    plan.layout.vertexBytes = vertexBytes;
    plan.layout.indexBytes = indexBytes;
    plan.layout.indexOffset = vertexBytes;
    plan.layout.stagingBytes = stagingBytes;
    plan.layout.vertexCount = static_cast<std::uint32_t>(vertexCount);
    plan.layout.indexCount = static_cast<std::uint32_t>(data.indices.size());
    plan.layout.indexed = !data.indices.empty();
    return plan;
}

void GpuMesh::destroy(const rhi::Device& device) noexcept {
    if (indexBuffer.buffer.valid()) {
        rhi::destroyBuffer(device, indexBuffer);
        indexBuffer = {};
    }
    if (vertexBuffer.buffer.valid()) {
        rhi::destroyBuffer(device, vertexBuffer);
        vertexBuffer = {};
    }
    vertexCount = 0;
    indexCount = 0;
    vertexStride = 0;
}

MeshUploader::MeshUploader(const rhi::Device& device, UploadLimits limits) : device_{device}, limits_{limits} {
    NXT_ASSERT_MSG(limits_.uploadsPerFrame > 0, "프레임당 업로드 수는 1 이상이어야 한다.");
    NXT_ASSERT_MSG(limits_.inFlightUploads > 0, "in-flight 업로드 수는 1 이상이어야 한다.");

    NXT_LOG_DEBUG(Renderer, Mesh, "mesh uploader created: bytesPerUpload={} uploadsPerFrame={} inFlight={}",
                  limits_.bytesPerUpload, limits_.uploadsPerFrame, limits_.inFlightUploads);
}

MeshUploader::~MeshUploader() = default;

std::optional<GpuMesh> MeshUploader::upload(const MeshUploadData& data) {
    const MeshUploadPlan plan = planMeshUpload(data, limits_.bytesPerUpload);
    if (!plan.ok()) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh upload rejected: error={} bytes={} stride={}", static_cast<int>(plan.error),
                      data.vertices.size(), data.vertexStride);
        return std::nullopt;
    }

    const MeshUploadLayout& layout = plan.layout;

    const rhi::BufferAllocation vertex =
        rhi::createBuffer(device_, rhi::BufferDesc{
                                       .size = layout.vertexBytes,
                                       .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::TransferDst,
                                       .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                   });

    rhi::BufferAllocation index{};
    if (layout.indexed) {
        index = rhi::createBuffer(device_, rhi::BufferDesc{
                                               .size = layout.indexBytes,
                                               .usage = rhi::BufferUsage::Index | rhi::BufferUsage::TransferDst,
                                               .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                           });
    }

    // 스테이징은 CPU가 채우고 GPU가 읽는 유일한 사본이다. fence가 신호되기 전에는
    // 해제하지 않는다.
    const rhi::BufferAllocation staging = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = layout.stagingBytes,
                     .usage = rhi::BufferUsage::TransferSrc,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });

    auto* mapped = static_cast<std::byte*>(
        rhi::mapMemory(device_, staging.memory, 0, static_cast<std::size_t>(layout.stagingBytes)));
    std::memcpy(mapped, data.vertices.data(), static_cast<std::size_t>(layout.vertexBytes));
    if (layout.indexed) {
        std::memcpy(mapped + layout.indexOffset, data.indices.data(), static_cast<std::size_t>(layout.indexBytes));
    }
    rhi::unmapMemory(device_, staging.memory);

    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_);
    const rhi::Fence fence = rhi::createFence(device_);

    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);

        encoder->copyBuffer(staging.buffer, vertex.buffer,
                            rhi::BufferCopy{
                                .srcOffset = 0,
                                .dstOffset = 0,
                                .size = layout.vertexBytes,
                            });

        if (layout.indexed) {
            encoder->copyBuffer(staging.buffer, index.buffer,
                                rhi::BufferCopy{
                                    .srcOffset = layout.indexOffset,
                                    .dstOffset = 0,
                                    .size = layout.indexBytes,
                                });
        }

        // transfer write를 정점·인덱스 읽기와 메모리 의존성으로 잇는다. fence 대기는
        // CPU 완료만 알리므로 이 barrier가 없으면 GPU가 복사 결과를 못 볼 수 있다.
        encoder->bufferBarrier(vertex.buffer,
                               rhi::BufferBarrier{.sourceStage = rhi::PipelineStage::Transfer,
                                                  .sourceAccess = rhi::Access::TransferWrite,
                                                  .destinationStage = rhi::PipelineStage::VertexInput,
                                                  .destinationAccess = rhi::Access::VertexAttributeRead});
        if (layout.indexed) {
            encoder->bufferBarrier(index.buffer,
                                   rhi::BufferBarrier{.sourceStage = rhi::PipelineStage::Transfer,
                                                      .sourceAccess = rhi::Access::TransferWrite,
                                                      .destinationStage = rhi::PipelineStage::VertexInput,
                                                      .destinationAccess = rhi::Access::IndexRead});
        }
    }
    rhi::endCommandBuffer(device_, commandBuffer);

    rhi::resetFence(device_, fence);
    rhi::submit(device_, commandBuffer, fence);
    rhi::waitFence(device_, fence);

    // fence가 신호됐으므로 staging과 업로드 command buffer를 안전하게 버린다.
    rhi::destroyCommandBuffer(device_, commandBuffer);
    rhi::destroyFence(device_, fence);
    rhi::destroyBuffer(device_, staging);

    NXT_LOG_DEBUG(Renderer, Mesh,
                  "mesh uploaded: vertices={} indices={} vertexBytes={} indexBytes={} stagingBytes={} indexed={}",
                  layout.vertexCount, layout.indexCount, layout.vertexBytes, layout.indexBytes, layout.stagingBytes,
                  layout.indexed);

    GpuMesh mesh;
    mesh.vertexBuffer = vertex;
    mesh.indexBuffer = index;
    mesh.vertexCount = layout.vertexCount;
    mesh.indexCount = layout.indexCount;
    mesh.vertexStride = data.vertexStride;
    mesh.vertexBytes = layout.vertexBytes;
    mesh.indexBytes = layout.indexBytes;
    return mesh;
}

} // namespace nxt::renderer
