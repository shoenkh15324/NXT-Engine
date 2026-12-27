#include <cstring>
#include <limits>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/core/time/time.hpp>
#include <nxt/renderer/mesh/mesh_upload.hpp>
#include <nxt/renderer/upload/upload_queue.hpp>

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

MeshUploader::MeshUploader(const rhi::Device& device, UploadLimits limits, AsyncUploadQueue* uploadQueue)
    : device_{device}, limits_{limits}, uploadQueue_{uploadQueue} {
    NXT_ASSERT_MSG(limits_.uploadsPerFrame > 0, "프레임당 업로드 수는 1 이상이어야 한다.");
    NXT_ASSERT_MSG(limits_.inFlightUploads > 0, "in-flight 업로드 수는 1 이상이어야 한다.");

    NXT_LOG_DEBUG(Renderer, Mesh, "mesh uploader created: bytesPerUpload={} uploadsPerFrame={} inFlight={} async={}",
                  limits_.bytesPerUpload, limits_.uploadsPerFrame, limits_.inFlightUploads,
                  (uploadQueue_ != nullptr) && uploadQueue_->active());
}

MeshUploader::~MeshUploader() = default;

MeshUploader::Buffers MeshUploader::createBuffers(const MeshUploadLayout& layout) const {
    Buffers buffers{};
    buffers.vertex = rhi::createBuffer(device_, rhi::BufferDesc{
                                                    .size = layout.vertexBytes,
                                                    .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::TransferDst,
                                                    .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                                });

    if (layout.indexed) {
        buffers.index = rhi::createBuffer(device_, rhi::BufferDesc{
                                                       .size = layout.indexBytes,
                                                       .usage = rhi::BufferUsage::Index | rhi::BufferUsage::TransferDst,
                                                       .memoryProperty = rhi::MemoryProperty::DeviceLocal,
                                                   });
    }

    buffers.staging = rhi::createBuffer(
        device_, rhi::BufferDesc{
                     .size = layout.stagingBytes,
                     .usage = rhi::BufferUsage::TransferSrc,
                     .memoryProperty = rhi::MemoryProperty::HostVisible | rhi::MemoryProperty::HostCoherent,
                 });
    return buffers;
}

void MeshUploader::fillStaging(const MeshUploadLayout& layout, const MeshUploadData& data,
                               const rhi::BufferAllocation& staging) const {
    auto* mapped = static_cast<std::byte*>(
        rhi::mapMemory(device_, staging.memory, 0, static_cast<std::size_t>(layout.stagingBytes)));
    NXT_ASSERT_MSG(mapped != nullptr, "메시 staging buffer를 매핑하지 못했다.");
    std::memcpy(mapped, data.vertices.data(), static_cast<std::size_t>(layout.vertexBytes));
    if (layout.indexed) {
        std::memcpy(mapped + layout.indexOffset, data.indices.data(), static_cast<std::size_t>(layout.indexBytes));
    }
    rhi::unmapMemory(device_, staging.memory);
}

void MeshUploader::destroyBuffers(Buffers& buffers) const noexcept {
    if (buffers.staging.buffer.valid()) {
        rhi::destroyBuffer(device_, buffers.staging);
    }
    if (buffers.index.buffer.valid()) {
        rhi::destroyBuffer(device_, buffers.index);
    }
    if (buffers.vertex.buffer.valid()) {
        rhi::destroyBuffer(device_, buffers.vertex);
    }
    buffers = {};
}

void MeshUploader::recordCopies(rhi::CommandEncoder& encoder, const Buffers& buffers,
                                const MeshUploadLayout& layout) const {
    encoder.copyBuffer(buffers.staging.buffer, buffers.vertex.buffer,
                       rhi::BufferCopy{
                           .srcOffset = 0,
                           .dstOffset = 0,
                           .size = layout.vertexBytes,
                       });
    if (layout.indexed) {
        encoder.copyBuffer(buffers.staging.buffer, buffers.index.buffer,
                           rhi::BufferCopy{
                               .srcOffset = layout.indexOffset,
                               .dstOffset = 0,
                               .size = layout.indexBytes,
                           });
    }
}

void MeshUploader::recordBarriers(rhi::CommandEncoder& encoder, const Buffers& buffers, const MeshUploadLayout& layout,
                                  rhi::PipelineStage destinationStage, rhi::Access vertexAccess,
                                  rhi::Access indexAccess) const {
    encoder.bufferBarrier(buffers.vertex.buffer, rhi::BufferBarrier{
                                                     .sourceStage = rhi::PipelineStage::Transfer,
                                                     .sourceAccess = rhi::Access::TransferWrite,
                                                     .destinationStage = destinationStage,
                                                     .destinationAccess = vertexAccess,
                                                 });
    if (layout.indexed) {
        encoder.bufferBarrier(buffers.index.buffer, rhi::BufferBarrier{
                                                        .sourceStage = rhi::PipelineStage::Transfer,
                                                        .sourceAccess = rhi::Access::TransferWrite,
                                                        .destinationStage = destinationStage,
                                                        .destinationAccess = indexAccess,
                                                    });
    }
}

bool MeshUploader::enqueueAsync(Buffers& buffers, const MeshUploadLayout& layout) {
    rhi::CommandEncoder* encoder = uploadQueue_->beginEncoder();
    if (encoder == nullptr) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh upload queue unavailable: bytes={}", layout.stagingBytes);
        return false;
    }

    recordCopies(*encoder, buffers, layout);
    // 업로드 큐는 transfer/compute family일 수 있으므로 Transfer 단계로 마무리하고,
    // 최종 가시성은 그래픽스 제출의 세마포어 wait에 맡긴다.
    recordBarriers(*encoder, buffers, layout, rhi::PipelineStage::Transfer, rhi::Access::None, rhi::Access::None);

    uploadQueue_->adoptStaging(buffers.staging, layout.stagingBytes);
    buffers.staging = {};
    uploadQueue_->noteUpload(1, layout.stagingBytes);

    NXT_LOG_DEBUG(Renderer, Mesh,
                  "mesh upload queued: vertices={} indices={} vertexBytes={} indexBytes={} stagingBytes={} "
                  "indexed={} role={}",
                  layout.vertexCount, layout.indexCount, layout.vertexBytes, layout.indexBytes, layout.stagingBytes,
                  layout.indexed, uploadQueueRoleName(uploadQueue_->role()));
    return true;
}

void MeshUploader::runSync(Buffers& buffers, const MeshUploadLayout& layout) {
    const rhi::CommandBuffer commandBuffer = rhi::createCommandBuffer(device_, rhi::QueueRole::Graphics);
    const rhi::Fence fence = rhi::createFence(device_);

    rhi::beginCommandBuffer(device_, commandBuffer);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer);
        recordCopies(*encoder, buffers, layout);
        recordBarriers(*encoder, buffers, layout, rhi::PipelineStage::VertexInput, rhi::Access::VertexAttributeRead,
                       rhi::Access::IndexRead);
    }
    rhi::endCommandBuffer(device_, commandBuffer);

    rhi::resetFence(device_, fence);
    rhi::submit(device_, commandBuffer, fence);
    rhi::waitFence(device_, fence);

    rhi::destroyCommandBuffer(device_, commandBuffer);
    rhi::destroyFence(device_, fence);
    rhi::destroyBuffer(device_, buffers.staging);
    buffers.staging = {};

    NXT_LOG_DEBUG(Renderer, Mesh,
                  "mesh uploaded: vertices={} indices={} vertexBytes={} indexBytes={} stagingBytes={} indexed={}",
                  layout.vertexCount, layout.indexCount, layout.vertexBytes, layout.indexBytes, layout.stagingBytes,
                  layout.indexed);
}

GpuMesh MeshUploader::makeGpuMesh(const Buffers& buffers, const MeshUploadLayout& layout,
                                  std::uint32_t vertexStride) noexcept {
    GpuMesh mesh;
    mesh.vertexBuffer = buffers.vertex;
    mesh.indexBuffer = buffers.index;
    mesh.vertexCount = layout.vertexCount;
    mesh.indexCount = layout.indexCount;
    mesh.vertexStride = vertexStride;
    mesh.vertexBytes = layout.vertexBytes;
    mesh.indexBytes = layout.indexBytes;
    return mesh;
}

std::optional<GpuMesh> MeshUploader::upload(const MeshUploadData& data) {
    const MeshUploadPlan plan = planMeshUpload(data, limits_.bytesPerUpload);
    if (!plan.ok()) {
        NXT_LOG_ERROR(Renderer, Mesh, "mesh upload rejected: error={} bytes={} stride={}", static_cast<int>(plan.error),
                      data.vertices.size(), data.vertexStride);
        return std::nullopt;
    }

    const MeshUploadLayout& layout = plan.layout;
    const bool asyncQueue = (uploadQueue_ != nullptr) && uploadQueue_->active();
    const core::time::Timestamp uploadCpuStart = core::time::now();

    Buffers buffers = createBuffers(layout);
    fillStaging(layout, data, buffers.staging);

    if (asyncQueue) {
        if (!enqueueAsync(buffers, layout)) {
            destroyBuffers(buffers);
            return std::nullopt;
        }
        uploadQueue_->addCpuNs((core::time::now() - uploadCpuStart).ns());
    } else {
        runSync(buffers, layout);
    }

    return makeGpuMesh(buffers, layout, data.vertexStride);
}

} // namespace nxt::renderer
