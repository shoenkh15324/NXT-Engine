#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/indirect/indirect_path.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <vector>

namespace nxt::renderer {

IndirectDrawPath::IndirectDrawPath(const rhi::Device& device, bool enabled)
    : device_(device),
      enabled_(enabled),
      drawBuffer_(makeIndirectBufferDesc(device.features(), IndirectDrawMode::NonIndexed)),
      indexedDrawBuffer_(makeIndirectBufferDesc(device.features(), IndirectDrawMode::Indexed)),
      drawUploader_(device, makeIndirectBufferDesc(device.features(), IndirectDrawMode::NonIndexed)),
      indexedDrawUploader_(device, makeIndirectBufferDesc(device.features(), IndirectDrawMode::Indexed)) {}

IndirectDrawPath::~IndirectDrawPath() {
    destroy();
}

void IndirectDrawPath::prepare(const FrameContext& context, const MeshRegistry& meshes) const {
    drawView_ = {};
    indexedDrawView_ = {};
    ready_ = false;

    if (!enabled_ || !context.indirect) {
        pathLogged_ = false;
        drawBuffer_.clearFrame(context.frameIndex);
        indexedDrawBuffer_.clearFrame(context.frameIndex);
        drawUploader_.clearFrame(context.frameIndex);
        indexedDrawUploader_.clearFrame(context.frameIndex);
        return;
    }

    std::vector<IndirectDrawCommand> plainCommands;
    std::vector<IndirectIndexedDrawCommand> indexedCommands;
    plainCommands.reserve(context.drawList.size());
    indexedCommands.reserve(context.drawList.size());

    for (const WorldObject* object : context.drawList) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);
        if ((entry != nullptr) && entry->draw.indexed()) {
            indexedCommands.push_back(IndirectIndexedDrawCommand{
                .indexCount = entry->draw.indexCount,
                .instanceCount = 1,
                .firstIndex = entry->draw.firstIndex,
                .vertexOffset = entry->draw.vertexOffset,
                .firstInstance = 0,
            });
        } else if (entry != nullptr) {
            plainCommands.push_back(IndirectDrawCommand{
                .vertexCount = entry->draw.vertexCount,
                .instanceCount = 1,
                .firstVertex = entry->draw.firstVertex,
                .firstInstance = 0,
            });
        } else {
            plainCommands.push_back(IndirectDrawCommand{
                .vertexCount = 3,
                .instanceCount = 1,
                .firstVertex = 0,
                .firstInstance = 0,
            });
        }
    }

    const IndirectBufferError plainError = drawBuffer_.record(context.frameIndex, plainCommands);
    const IndirectBufferError indexedError = indexedDrawBuffer_.recordIndexed(context.frameIndex, indexedCommands);
    if ((plainError != IndirectBufferError::None) || (indexedError != IndirectBufferError::None)) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect record failed: plain={} indexed={} draws={}",
                      static_cast<int>(plainError), static_cast<int>(indexedError), context.drawList.size());
        drawBuffer_.clearFrame(context.frameIndex);
        indexedDrawBuffer_.clearFrame(context.frameIndex);
        drawUploader_.clearFrame(context.frameIndex);
        indexedDrawUploader_.clearFrame(context.frameIndex);
        pathLogged_ = false;
        return;
    }

    if (!plainCommands.empty()) {
        drawView_ = drawUploader_.upload(context.frameIndex, drawBuffer_);
    } else {
        drawUploader_.clearFrame(context.frameIndex);
    }
    if (!indexedCommands.empty()) {
        indexedDrawView_ = indexedDrawUploader_.upload(context.frameIndex, indexedDrawBuffer_);
    } else {
        indexedDrawUploader_.clearFrame(context.frameIndex);
    }

    const bool plainOk = plainCommands.empty() || drawView_.valid();
    const bool indexedOk = indexedCommands.empty() || indexedDrawView_.valid();
    if (!plainOk || !indexedOk) {
        drawView_ = {};
        indexedDrawView_ = {};
        pathLogged_ = false;
        return;
    }

    ready_ = true;
    if (!pathLogged_) {
        const std::size_t totalDraws = plainCommands.size() + indexedCommands.size();
        const std::uint64_t uploadedBytes =
            drawUploader_.stats().uploadedBytes + indexedDrawUploader_.stats().uploadedBytes;
        NXT_LOG_INFO(Renderer, Passes, "indirect path active: draws={} uploadedBytes={}", totalDraws, uploadedBytes);
        pathLogged_ = true;
    }
}

IndirectPathStats IndirectDrawPath::stats() const noexcept {
    return IndirectPathStats{
        .drawBuffer = drawBuffer_.stats(),
        .indexedDrawBuffer = indexedDrawBuffer_.stats(),
        .drawUpload = drawUploader_.stats(),
        .indexedUpload = indexedDrawUploader_.stats(),
    };
}

void IndirectDrawPath::logStartup() const {
    const IndirectPathStats current = stats();
    const IndirectBufferStats& indirectStats = current.drawBuffer;
    const IndirectBufferStats& indexedIndirectStats = current.indexedDrawBuffer;
    NXT_LOG_INFO(Renderer, None,
                 "indirect buffer contract: enabled={} frameSlots={} maxDraws={} drawStride={} indexedStride={} "
                 "slotBytes={} memoryBytes={}",
                 indirectStats.enabled, indirectStats.frameSlots, indirectStats.maxDrawsPerFrame, indirectStats.stride,
                 indexedIndirectStats.stride, indirectStats.slotBytes,
                 indirectStats.memoryBytes + indexedIndirectStats.memoryBytes);
}

void IndirectDrawPath::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;

    const IndirectPathStats current = stats();
    drawUploader_.destroy();
    indexedDrawUploader_.destroy();
    NXT_LOG_INFO(Renderer, Passes, "indirect GPU buffers cleared: buffers={} bytes={} allocations={}",
                 current.drawUpload.bufferCount + current.indexedUpload.bufferCount,
                 current.drawUpload.allocatedBytes + current.indexedUpload.allocatedBytes,
                 current.drawUpload.allocationCount + current.indexedUpload.allocationCount);

    const IndirectBufferStats indirectStats = drawBuffer_.stats();
    const IndirectBufferStats indexedIndirectStats = indexedDrawBuffer_.stats();
    drawBuffer_.clear();
    indexedDrawBuffer_.clear();
    NXT_LOG_INFO(Renderer, None, "indirect buffers cleared: allocatedSlots={} memoryBytes={}",
                 indirectStats.allocatedSlots + indexedIndirectStats.allocatedSlots,
                 indirectStats.memoryBytes + indexedIndirectStats.memoryBytes);

    drawView_ = {};
    indexedDrawView_ = {};
    ready_ = false;
    pathLogged_ = false;
}

} // namespace nxt::renderer
