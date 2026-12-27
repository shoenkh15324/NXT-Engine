#include <algorithm>
#include <array>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/texture/texture_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <utility>
#include <vector>

namespace nxt::renderer {

namespace {

constexpr std::uint32_t kMaxSources = kMaxIndirectDrawsPerFrame;
constexpr std::uint32_t kPlainStride = kIndirectDrawCommandSize;
constexpr std::uint32_t kIndexedStride = kIndirectIndexedDrawCommandSize;

struct alignas(16) GpuCullPushConstants {
    math::Mat4 viewProjection{};
    std::uint32_t count{0};
    std::uint32_t cullingEnabled{0};
    std::uint32_t multiIndirect{0};
    std::uint32_t stage{0};
};

static_assert(sizeof(GpuCullPushConstants) == 80, "GpuCullPushConstants는 80바이트여야 한다.");

struct alignas(16) SegmentGpuDesc {
    std::uint32_t firstSource{0};
    std::uint32_t sourceCount{0};
    std::uint32_t drawKind{0};
    std::uint32_t blockStart{0};
};

static_assert(sizeof(SegmentGpuDesc) == 16u, "SegmentGpuDesc는 16바이트여야 한다.");

[[nodiscard]]
std::uint64_t byteMismatch(const void* lhs, const void* rhs, std::size_t bytes) noexcept {
    if (bytes == 0) {
        return 0;
    }
    return (std::memcmp(lhs, rhs, bytes) == 0) ? 0u : static_cast<std::uint64_t>(bytes);
}

[[nodiscard]]
bool sourceVisibleCpu(const IndirectCullSource& source, bool cullingEnabled, const math::Frustum& worldFrustum,
                      const math::Frustum& clipFrustum) noexcept {
    if (!cullingEnabled) {
        return true;
    }
    const math::Aabb bounds{.min = {source.boundsMin.x, source.boundsMin.y, source.boundsMin.z},
                            .max = {source.boundsMax.x, source.boundsMax.y, source.boundsMax.z}};
    const bool worldSpace = source.params.z > 0.5f;
    return math::intersects(bounds, worldSpace ? worldFrustum : clipFrustum);
}

struct MultiSegmentKey {
    std::uint32_t pipelineKind{0};
    std::uint32_t drawKind{0};
    std::uint32_t meshIndex{0};
    std::uint32_t meshGeneration{0};
    std::uint32_t textureIndex{0};
    std::uint32_t textureGeneration{0};

    [[nodiscard]]
    bool operator<(const MultiSegmentKey& other) const noexcept {
        if (pipelineKind != other.pipelineKind) {
            return pipelineKind < other.pipelineKind;
        }
        if (drawKind != other.drawKind) {
            return drawKind < other.drawKind;
        }
        if (meshIndex != other.meshIndex) {
            return meshIndex < other.meshIndex;
        }
        if (meshGeneration != other.meshGeneration) {
            return meshGeneration < other.meshGeneration;
        }
        if (textureIndex != other.textureIndex) {
            return textureIndex < other.textureIndex;
        }
        return textureGeneration < other.textureGeneration;
    }

    [[nodiscard]]
    bool operator==(const MultiSegmentKey& other) const noexcept {
        return (pipelineKind == other.pipelineKind) && (drawKind == other.drawKind) &&
               (meshIndex == other.meshIndex) && (meshGeneration == other.meshGeneration) &&
               (textureIndex == other.textureIndex) && (textureGeneration == other.textureGeneration);
    }
};

struct MultiSourceCandidate {
    IndirectCullSource source{};
    MultiSegmentKey key{};
    MeshHandle mesh{};
    TextureHandle texture{};
};

[[nodiscard]]
IndirectObjectRecord makeObjectRecordFromSource(const IndirectCullSource& source, std::uint32_t sourceIndex,
                                                std::uint32_t visibleOrdinal, std::uint32_t segmentIndex) noexcept {
    IndirectObjectRecord record{};
    record.transform = source.transform;
    record.baseColor = source.baseColor;
    record.params = source.params;
    record.indices = {source.indices[0], 0u, 0u, 0u};
    record.meta = {source.kind, sourceIndex, visibleOrdinal, segmentIndex};
    return record;
}

} // namespace

IndirectGpuWriter::IndirectGpuWriter(const rhi::Device& device, bool enabled, bool gpuCull, bool multiIndirect,
                                     bool verify, std::span<const std::uint32_t> compactShader,
                                     std::span<const std::uint32_t> cullShader)
    : device_(device),
      enabled_(enabled && ((gpuCull || multiIndirect) ? !cullShader.empty() : !compactShader.empty())),
      gpuCull_(gpuCull && enabled_),
      multiIndirect_(multiIndirect && enabled_),
      verify_(verify) {
    const std::array<rhi::DescriptorBinding, 1> recordBindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::VertexFragment, .count = 1},
    }};
    objectRecordLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = recordBindings});
    recordPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = kIndirectBufferFrameSlots,
                                         .storageBuffers = kIndirectBufferFrameSlots});

    if (!enabled_) {
        return;
    }

    if (gpuCull_ || multiIndirect_) {
        cullShader_ = rhi::createShader(device_, cullShader);
        allocateCullResources();
    } else {
        compactShader_ = rhi::createShader(device_, compactShader);
        allocateCompactResources();
    }

    if (verify_) {
        verifyCommandBuffer_ = rhi::createCommandBuffer(device_);
        verifyFence_ = rhi::createFence(device_);
    }
}

IndirectGpuWriter::~IndirectGpuWriter() {
    destroy();
}

void IndirectGpuWriter::destroyMapped(MappedBuffer& buffer) noexcept {
    if (buffer.mapped != nullptr) {
        rhi::unmapMemory(device_, buffer.allocation.memory);
        buffer.mapped = nullptr;
    }
    if (buffer.allocation.buffer.valid()) {
        rhi::destroyBuffer(device_, buffer.allocation);
    }
    buffer = {};
}

void IndirectGpuWriter::allocateCompactResources() {
    const std::array<rhi::DescriptorBinding, 3> bindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 1, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 2, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
    }};
    compactSetLayout_ =
        rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    compactPool_ = rhi::createDescriptorPool(
        device_, rhi::DescriptorPoolDesc{.maxSets = kIndirectBufferFrameSlots,
                                         .storageBuffers = kIndirectBufferFrameSlots * 3u});
    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        compactSets_[i] = rhi::allocateDescriptorSet(device_, compactPool_, compactSetLayout_);
    }

    const rhi::PushConstantRange pushRange{.stage = rhi::ShaderStage::Compute, .offset = 0, .size = 4};
    const rhi::ComputePipelineDesc pipelineDesc{
        .computeShader = compactShader_,
        .pushConstants = std::span{&pushRange, 1},
        .descriptorSetLayouts = std::span{&compactSetLayout_, 1},
    };
    compactPipeline_ = rhi::createComputePipeline(device_, pipelineDesc);

    const std::uint64_t sourceTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kIndirectSourceSize;
    const std::uint64_t plainTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kPlainStride;
    const std::uint64_t indexedTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kIndexedStride;

    sourceBuffer_.allocation =
        rhi::createBuffer(device_, rhi::BufferDesc{.size = sourceTotal, .usage = rhi::BufferUsage::Storage});
    sourceBuffer_.mapped =
        rhi::mapMemory(device_, sourceBuffer_.allocation.memory, 0, static_cast<std::size_t>(sourceTotal));
    plainBuffer_.allocation = rhi::createBuffer(
        device_, rhi::BufferDesc{.size = plainTotal, .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect});
    plainBuffer_.mapped =
        rhi::mapMemory(device_, plainBuffer_.allocation.memory, 0, static_cast<std::size_t>(plainTotal));
    indexedBuffer_.allocation = rhi::createBuffer(
        device_, rhi::BufferDesc{.size = indexedTotal, .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect});
    indexedBuffer_.mapped =
        rhi::mapMemory(device_, indexedBuffer_.allocation.memory, 0, static_cast<std::size_t>(indexedTotal));

    const std::uint64_t sourceSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectSourceSize;
    const std::uint64_t plainSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kPlainStride;
    const std::uint64_t indexedSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kIndexedStride;
    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        rhi::updateStorageBuffer(device_, compactSets_[i], 0, sourceBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * sourceSlotBytes, sourceSlotBytes);
        rhi::updateStorageBuffer(device_, compactSets_[i], 1, plainBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * plainSlotBytes, plainSlotBytes);
        rhi::updateStorageBuffer(device_, compactSets_[i], 2, indexedBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * indexedSlotBytes, indexedSlotBytes);
    }
}

void IndirectGpuWriter::allocateCullResources() {
    const std::array<rhi::DescriptorBinding, 9> bindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 1, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 2, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 3, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 4, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 5, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 6, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 7, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 8, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
    }};
    cullSetLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    cullPool_ =
        rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{.maxSets = kIndirectBufferFrameSlots,
                                                                   .storageBuffers = kIndirectBufferFrameSlots * 9u});

    const rhi::PushConstantRange pushRange{
        .stage = rhi::ShaderStage::Compute,
        .offset = 0,
        .size = static_cast<std::uint32_t>(sizeof(GpuCullPushConstants)),
    };
    const rhi::ComputePipelineDesc pipelineDesc{
        .computeShader = cullShader_,
        .pushConstants = std::span{&pushRange, 1},
        .descriptorSetLayouts = std::span{&cullSetLayout_, 1},
    };
    cullPipeline_ = rhi::createComputePipeline(device_, pipelineDesc);
}

void IndirectGpuWriter::ensureCullSlot(std::uint32_t slotIndex) const {
    CullSlot& slot = cullSlots_[slotIndex];
    if (slot.allocated) {
        return;
    }

    const auto createMapped = [this](std::uint64_t size, rhi::BufferUsage usage, MappedBuffer& out) {
        out.allocation = rhi::createBuffer(device_, rhi::BufferDesc{.size = size, .usage = usage});
        out.mapped = rhi::mapMemory(device_, out.allocation.memory, 0, static_cast<std::size_t>(size));
    };

    const std::uint64_t sourceBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectCullSourceSize;
    const std::uint64_t plainBytes = static_cast<std::uint64_t>(kMaxSources) * kPlainStride;
    const std::uint64_t indexedBytes = static_cast<std::uint64_t>(kMaxSources) * kIndexedStride;
    const std::uint64_t recordBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectObjectRecordSize;
    const std::uint64_t countBytes = static_cast<std::uint64_t>(kIndirectMultiCountHeader + kMaxSources) * sizeof(std::uint32_t);
    const std::uint64_t segmentBytes = static_cast<std::uint64_t>(kMaxSources) * sizeof(SegmentGpuDesc);
    const std::uint64_t blockSumBytes = static_cast<std::uint64_t>(kMaxSources) * 3u * sizeof(std::uint32_t);
    const std::uint64_t blockOffsetBytes = static_cast<std::uint64_t>(kMaxSources) * sizeof(std::uint32_t);
    const std::uint64_t visibleBytes = static_cast<std::uint64_t>(kMaxSources) * sizeof(std::uint32_t);

    createMapped(sourceBytes, rhi::BufferUsage::Storage, slot.source);
    createMapped(recordBytes, rhi::BufferUsage::Storage, slot.records);
    createMapped(plainBytes, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, slot.sourcePlain);
    createMapped(indexedBytes, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, slot.sourceIndexed);
    createMapped(countBytes, rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect, slot.counts);
    createMapped(segmentBytes, rhi::BufferUsage::Storage, slot.segmentDescs);
    createMapped(blockSumBytes, rhi::BufferUsage::Storage, slot.blockSums);
    createMapped(blockOffsetBytes, rhi::BufferUsage::Storage, slot.blockOffsets);
    createMapped(visibleBytes, rhi::BufferUsage::Storage, slot.sourceVisible);

    slot.set = rhi::allocateDescriptorSet(device_, cullPool_, cullSetLayout_);
    rhi::updateStorageBuffer(device_, slot.set, 0, slot.source.allocation.buffer, 0, sourceBytes);
    rhi::updateStorageBuffer(device_, slot.set, 1, slot.sourcePlain.allocation.buffer, 0, plainBytes);
    rhi::updateStorageBuffer(device_, slot.set, 2, slot.sourceIndexed.allocation.buffer, 0, indexedBytes);
    rhi::updateStorageBuffer(device_, slot.set, 3, slot.records.allocation.buffer, 0, recordBytes);
    rhi::updateStorageBuffer(device_, slot.set, 4, slot.counts.allocation.buffer, 0, countBytes);
    rhi::updateStorageBuffer(device_, slot.set, 5, slot.segmentDescs.allocation.buffer, 0, segmentBytes);
    rhi::updateStorageBuffer(device_, slot.set, 6, slot.blockSums.allocation.buffer, 0, blockSumBytes);
    rhi::updateStorageBuffer(device_, slot.set, 7, slot.blockOffsets.allocation.buffer, 0, blockOffsetBytes);
    rhi::updateStorageBuffer(device_, slot.set, 8, slot.sourceVisible.allocation.buffer, 0, visibleBytes);
    slot.recordSet = rhi::allocateDescriptorSet(device_, recordPool_, objectRecordLayout_);
    rhi::updateStorageBuffer(device_, slot.recordSet, 0, slot.records.allocation.buffer, 0, recordBytes);
    slot.allocatedBytes = sourceBytes + plainBytes + indexedBytes + recordBytes + countBytes + segmentBytes +
                          blockSumBytes + blockOffsetBytes + visibleBytes;
    slot.allocated = true;
    cullBufferCount_ += 9u;
    cullBufferBytes_ += slot.allocatedBytes;
    cullBufferAllocationCount_ += 9u;
}

void IndirectGpuWriter::destroyCullSlot(CullSlot& slot) noexcept {
    if (!slot.allocated) {
        return;
    }
    cullBufferCount_ -= 9u;
    cullBufferBytes_ -= slot.allocatedBytes;
    slot.allocatedBytes = 0;
    if (slot.recordSet.valid()) {
        rhi::freeDescriptorSet(device_, recordPool_, slot.recordSet);
        slot.recordSet = {};
    }
    if (slot.set.valid()) {
        rhi::freeDescriptorSet(device_, cullPool_, slot.set);
        slot.set = {};
    }
    destroyMapped(slot.source);
    destroyMapped(slot.records);
    destroyMapped(slot.sourcePlain);
    destroyMapped(slot.sourceIndexed);
    destroyMapped(slot.counts);
    destroyMapped(slot.segmentDescs);
    destroyMapped(slot.blockSums);
    destroyMapped(slot.blockOffsets);
    destroyMapped(slot.sourceVisible);
    slot.allocated = false;
}

void IndirectGpuWriter::prepare(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                                const TextureRegistry& textures, bool bindless, std::uint32_t fallbackTextureIndex,
                                const IndirectBuffer& cpuPlain, const IndirectBuffer& cpuIndexed) const {
    drawView_ = {};
    indexedDrawView_ = {};
    sourcePlainView_ = {};
    sourceIndexedView_ = {};
    multiPlainView_ = {};
    multiIndexedView_ = {};
    multiCountBuffer_ = {};
    multiRecordSet_ = {};
    multiSegments_.clear();
    ready_ = false;
    mismatchBytes_ = 0;
    sourceBytes_ = 0;
    pendingAsync_ = false;
    pendingSlot_ = kInvalidIndirectSlot;
    pendingSegmentCount_ = 0;
    pendingMaxBlocksPerSegment_ = 0;

    if (!enabled_) {
        return;
    }

    const std::uint32_t slot = indirectBufferSlot(context.frameIndex, kIndirectBufferFrameSlots);
    if (slot == kInvalidIndirectSlot) {
        return;
    }

    if (multiIndirect_) {
        prepareMulti(context, world, meshes, textures, bindless, fallbackTextureIndex, slot);
        return;
    }

    if (gpuCull_) {
        if (!context.gpuCull || world.objects().empty()) {
            return;
        }
        if (world.objects().size() > kMaxSources) {
            NXT_LOG_ERROR(Renderer, Passes, "gpu cull capacity exceeded: objects={} max={}",
                          world.objects().size(), kMaxSources);
            return;
        }

        ensureCullSlot(slot);
        CullSlot& cullSlot = cullSlots_[slot];

        std::vector<IndirectCullSource> sources;
        sources.reserve(world.objects().size());
        for (const SceneProxy& object : world.objects()) {
            const GpuMeshEntry* entry = meshes.find(object.mesh);
            IndirectCullSource source{};
            source.transform = object.model;
            source.boundsMin = math::Vec4{object.bounds.min.x, object.bounds.min.y, object.bounds.min.z, 0.0f};
            source.boundsMax = math::Vec4{object.bounds.max.x, object.bounds.max.y, object.bounds.max.z, 0.0f};
            source.baseColor = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f};
            source.params = math::Vec4{object.metallic, object.roughness,
                                       (object.space == ObjectSpace::World) ? 1.0f : 0.0f, 0.0f};
            source.indices = {object.texture.valid() ? object.texture.index() : 0u, 0u, 0u, 0u};
            if ((entry != nullptr) && entry->draw.indexed()) {
                source.kind = 1u;
                source.count = entry->draw.indexCount;
                source.first = entry->draw.firstIndex;
                source.vertexOffset = entry->draw.vertexOffset;
            } else if (entry != nullptr) {
                source.kind = 0u;
                source.count = entry->draw.vertexCount;
                source.first = entry->draw.firstVertex;
                source.vertexOffset = 0u;
            } else {
                source.kind = 0u;
                source.count = 3u;
                source.first = 0u;
                source.vertexOffset = 0u;
            }
            sources.push_back(source);
        }

        const std::size_t copyBytes = sources.size() * sizeof(IndirectCullSource);
        std::memcpy(cullSlot.source.mapped, sources.data(), copyBytes);
        sourceBytes_ = static_cast<std::uint64_t>(copyBytes);

        sourcePlainView_ = IndirectGpuView{
            .buffer = cullSlot.sourcePlain.allocation.buffer,
            .byteOffset = 0,
            .stride = kPlainStride,
            .count = static_cast<std::uint32_t>(sources.size()),
            .mode = IndirectDrawMode::NonIndexed,
        };
        sourceIndexedView_ = IndirectGpuView{
            .buffer = cullSlot.sourceIndexed.allocation.buffer,
            .byteOffset = 0,
            .stride = kIndexedStride,
            .count = static_cast<std::uint32_t>(sources.size()),
            .mode = IndirectDrawMode::Indexed,
        };

        auto* segmentDescs = static_cast<SegmentGpuDesc*>(cullSlot.segmentDescs.mapped);
        segmentDescs[0] = SegmentGpuDesc{
            .firstSource = 0u,
            .sourceCount = static_cast<std::uint32_t>(sources.size()),
            .drawKind = 0u,
            .blockStart = 0u,
        };

        pendingSlot_ = slot;
        pendingCount_ = static_cast<std::uint32_t>(sources.size());
        pendingSegmentCount_ = 1u;
        pendingMaxBlocksPerSegment_ = (pendingCount_ + kIndirectCullWorkgroupSize - 1u) / kIndirectCullWorkgroupSize;
        pendingViewProjection_ = context.projection * context.view;
        pendingCullingEnabled_ = context.cullingEnabled;

        if (verify_) {
            runVerifySync(slot, true);
            verifyCull(context, world, meshes, sources, slot);
            return;
        }

        ready_ = true;
        pendingAsync_ = true;
        if (!logged_) {
            NXT_LOG_INFO(Renderer, Passes, "indirect gpu cull active: objects={} verify=off", sources.size());
            logged_ = true;
        }
        return;
    }

    if (!context.indirect || context.drawList.empty()) {
        return;
    }
    if (context.drawList.size() > kMaxSources) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect gpu writer capacity exceeded: draws={} max={}",
                      context.drawList.size(), kMaxSources);
        return;
    }

    std::vector<IndirectSource> sources;
    sources.reserve(context.drawList.size());
    for (const WorldObject* object : context.drawList) {
        const GpuMeshEntry* entry = meshes.find(object->mesh);
        IndirectSource source{};
        source.visible = 1u;
        if ((entry != nullptr) && entry->draw.indexed()) {
            source.kind = 1u;
            source.count = entry->draw.indexCount;
            source.first = entry->draw.firstIndex;
            source.vertexOffset = entry->draw.vertexOffset;
        } else if (entry != nullptr) {
            source.kind = 0u;
            source.count = entry->draw.vertexCount;
            source.first = entry->draw.firstVertex;
        } else {
            source.kind = 0u;
            source.count = 3u;
            source.first = 0u;
        }
        sources.push_back(source);
    }

    const std::uint64_t sourceOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndirectSourceSize;
    const std::uint64_t plainOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kPlainStride;
    const std::uint64_t indexedOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndexedStride;
    std::memcpy(static_cast<std::byte*>(sourceBuffer_.mapped) + sourceOffset, sources.data(),
                sources.size() * sizeof(IndirectSource));
    sourceBytes_ = static_cast<std::uint64_t>(sources.size() * sizeof(IndirectSource));

    const IndirectBufferView cpuPlainView = cpuPlain.viewFor(context.frameIndex);
    const IndirectBufferView cpuIndexedView = cpuIndexed.viewFor(context.frameIndex);

    pendingSlot_ = slot;
    pendingCount_ = static_cast<std::uint32_t>(sources.size());

    if (verify_) {
        runVerifySync(slot, false);
        verifyCompact(context, cpuPlainView, cpuIndexedView, slot, sources);
        return;
    }

    const std::uint32_t expectedPlain = cpuPlainView.valid() ? cpuPlainView.count : 0u;
    const std::uint32_t expectedIndexed = cpuIndexedView.valid() ? cpuIndexedView.count : 0u;
    if (expectedPlain > 0) {
        drawView_ = IndirectGpuView{
            .buffer = plainBuffer_.allocation.buffer,
            .byteOffset = plainOffset,
            .stride = kPlainStride,
            .count = expectedPlain,
            .mode = IndirectDrawMode::NonIndexed,
        };
    }
    if (expectedIndexed > 0) {
        indexedDrawView_ = IndirectGpuView{
            .buffer = indexedBuffer_.allocation.buffer,
            .byteOffset = indexedOffset,
            .stride = kIndexedStride,
            .count = expectedIndexed,
            .mode = IndirectDrawMode::Indexed,
        };
    }
    ready_ = true;
    pendingAsync_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes, "indirect gpu writer active: plain={} indexed={} verify=off",
                     expectedPlain, expectedIndexed);
        logged_ = true;
    }
}

void IndirectGpuWriter::prepareMulti(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                                     const TextureRegistry& textures, bool bindless, std::uint32_t fallbackTextureIndex,
                                     std::uint32_t slot) const {
    if (!context.multiIndirect) {
        return;
    }

    std::vector<MultiSourceCandidate> candidates;
    const auto appendObject = [&](const SceneProxy& object) {
        const GpuMeshEntry* entry = meshes.find(object.mesh);
        const GpuTexture* texture = object.texture.valid() ? textures.find(object.texture) : nullptr;
        const bool textured = bindless ? ((texture != nullptr) && (texture->bindlessIndex != kInvalidBindlessIndex))
                                       : ((texture != nullptr) && texture->descriptorSet.valid());
        const MeshHandle effectiveMesh = (entry != nullptr) ? object.mesh : MeshHandle{};
        const TextureHandle effectiveTexture = (!bindless && textured) ? object.texture : TextureHandle{};

        MultiSourceCandidate candidate{};
        candidate.source.transform = object.model;
        candidate.source.boundsMin = math::Vec4{object.bounds.min.x, object.bounds.min.y, object.bounds.min.z, 0.0f};
        candidate.source.boundsMax = math::Vec4{object.bounds.max.x, object.bounds.max.y, object.bounds.max.z, 0.0f};
        candidate.source.baseColor = math::Vec4{object.color.x, object.color.y, object.color.z, 1.0f};
        candidate.source.params = math::Vec4{object.metallic, object.roughness,
                                             (object.space == ObjectSpace::World) ? 1.0f : 0.0f,
                                             textured ? 1.0f : 0.0f};
        const std::uint32_t textureIndex =
            bindless ? (textured ? texture->bindlessIndex : fallbackTextureIndex) : 0u;
        candidate.source.indices = {textureIndex, 0u, 0u, 0u};
        if ((entry != nullptr) && entry->draw.indexed()) {
            candidate.source.kind = 1u;
            candidate.source.count = entry->draw.indexCount;
            candidate.source.first = entry->draw.firstIndex;
            candidate.source.vertexOffset = entry->draw.vertexOffset;
        } else if (entry != nullptr) {
            candidate.source.kind = 0u;
            candidate.source.count = entry->draw.vertexCount;
            candidate.source.first = entry->draw.firstVertex;
            candidate.source.vertexOffset = 0u;
        } else {
            candidate.source.kind = 0u;
            candidate.source.count = 3u;
            candidate.source.first = 0u;
            candidate.source.vertexOffset = 0u;
        }

        candidate.key = MultiSegmentKey{
            .pipelineKind = (entry != nullptr) ? 1u : 0u,
            .drawKind = candidate.source.kind,
            .meshIndex = effectiveMesh.index(),
            .meshGeneration = effectiveMesh.generation(),
            .textureIndex = effectiveTexture.index(),
            .textureGeneration = effectiveTexture.generation(),
        };
        candidate.mesh = effectiveMesh;
        candidate.texture = effectiveTexture;
        candidates.push_back(candidate);
    };

    if (gpuCull_ && context.gpuCull) {
        for (const SceneProxy& object : world.objects()) {
            appendObject(object);
        }
    } else {
        if (!context.indirect || context.drawList.empty()) {
            return;
        }
        for (const WorldObject* object : context.drawList) {
            appendObject(*object);
        }
    }

    if (candidates.empty()) {
        return;
    }
    if (candidates.size() > kMaxSources) {
        NXT_LOG_ERROR(Renderer, Passes, "multi indirect capacity exceeded: objects={} max={}", candidates.size(),
                      kMaxSources);
        return;
    }

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const MultiSourceCandidate& lhs, const MultiSourceCandidate& rhs) {
                         return lhs.key < rhs.key;
                     });

    std::vector<IndirectCullSource> sources;
    sources.reserve(candidates.size());
    std::vector<IndirectMultiDrawSegment> segments;
    segments.reserve(candidates.size());
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const bool keyChanged = (index == 0) || !(candidates[index].key == candidates[index - 1].key);
        const bool chunkFull = !segments.empty() && (segments.back().sourceCount >= kIndirectMultiSegmentChunk);
        if (keyChanged || chunkFull) {
            segments.push_back(IndirectMultiDrawSegment{
                .firstSource = static_cast<std::uint32_t>(index),
                .sourceCount = 0u,
                .drawKind = candidates[index].key.drawKind,
                .mesh = candidates[index].mesh,
                .texture = candidates[index].texture,
            });
        }
        const std::uint32_t segmentIndex = static_cast<std::uint32_t>(segments.size() - 1u);
        candidates[index].source.indices[1] = segmentIndex;
        ++segments.back().sourceCount;
        sources.push_back(candidates[index].source);
    }

    ensureCullSlot(slot);
    CullSlot& cullSlot = cullSlots_[slot];
    const std::size_t copyBytes = sources.size() * sizeof(IndirectCullSource);
    std::memcpy(cullSlot.source.mapped, sources.data(), copyBytes);
    sourceBytes_ = static_cast<std::uint64_t>(copyBytes);
    auto* segmentDescs = static_cast<SegmentGpuDesc*>(cullSlot.segmentDescs.mapped);
    std::uint32_t nextBlockStart = 0u;
    std::uint32_t maxBlocksPerSegment = 0u;
    for (std::size_t index = 0; index < segments.size(); ++index) {
        const std::uint32_t blocks =
            (segments[index].sourceCount + kIndirectCullWorkgroupSize - 1u) / kIndirectCullWorkgroupSize;
        segmentDescs[index] = SegmentGpuDesc{
            .firstSource = segments[index].firstSource,
            .sourceCount = segments[index].sourceCount,
            .drawKind = segments[index].drawKind,
            .blockStart = nextBlockStart,
        };
        nextBlockStart += blocks;
        maxBlocksPerSegment = std::max(maxBlocksPerSegment, blocks);
    }
    auto* counts = static_cast<std::uint32_t*>(cullSlot.counts.mapped);
    counts[0] = 0u;
    counts[1] = 0u;
    counts[2] = 0u;
    counts[3] = 0u;

    const std::uint32_t totalSources = static_cast<std::uint32_t>(sources.size());
    multiPlainView_ = IndirectGpuView{
        .buffer = cullSlot.sourcePlain.allocation.buffer,
        .byteOffset = 0,
        .stride = kPlainStride,
        .count = totalSources,
        .mode = IndirectDrawMode::NonIndexed,
    };
    multiIndexedView_ = IndirectGpuView{
        .buffer = cullSlot.sourceIndexed.allocation.buffer,
        .byteOffset = 0,
        .stride = kIndexedStride,
        .count = totalSources,
        .mode = IndirectDrawMode::Indexed,
    };
    multiCountBuffer_ = cullSlot.counts.allocation.buffer;
    multiRecordSet_ = cullSlot.recordSet;
    multiSegments_ = std::move(segments);

    pendingSlot_ = slot;
    pendingCount_ = totalSources;
    pendingSegmentCount_ = static_cast<std::uint32_t>(multiSegments_.size());
    pendingMaxBlocksPerSegment_ = maxBlocksPerSegment;
    pendingViewProjection_ = context.projection * context.view;
    pendingCullingEnabled_ = gpuCull_ && context.gpuCull ? context.cullingEnabled : false;

    if (verify_) {
        runVerifySync(slot, true);
        verifyMulti(context, sources, multiSegments(), slot, pendingCullingEnabled_);
        return;
    }

    ready_ = true;
    pendingAsync_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes, "indirect multi active: objects={} segments={} verify=off", sources.size(),
                     multiSegments_.size());
        logged_ = true;
    }
}

void IndirectGpuWriter::verifyMulti(const FrameContext& context, const std::vector<IndirectCullSource>& sources,
                                    std::span<const IndirectMultiDrawSegment> segments, std::uint32_t slot,
                                    bool cullingEnabled) const {
    const CullSlot& cullSlot = cullSlots_[slot];
    const math::Frustum worldFrustum = math::Frustum::fromViewProjection(context.projection * context.view);
    const math::Frustum clipFrustum = math::Frustum::clipSpace();
    const auto* gpuCounts = static_cast<const std::uint32_t*>(cullSlot.counts.mapped);

    std::uint64_t mismatch = 0;
    std::uint32_t totalPlain = 0;
    std::uint32_t totalIndexed = 0;
    std::uint32_t totalVisible = 0;

    for (std::size_t segmentIndex = 0; segmentIndex < segments.size(); ++segmentIndex) {
        const IndirectMultiDrawSegment& segment = segments[segmentIndex];
        std::vector<IndirectDrawCommand> expectedPlain;
        std::vector<std::uint32_t> expectedIndexed;
        std::vector<IndirectObjectRecord> expectedRecords;
        for (std::uint32_t local = 0; local < segment.sourceCount; ++local) {
            const std::uint32_t sourceIndex = segment.firstSource + local;
            const IndirectCullSource& source = sources[sourceIndex];
            if (!sourceVisibleCpu(source, cullingEnabled, worldFrustum, clipFrustum)) {
                continue;
            }
            const std::uint32_t localVisibleOrdinal = static_cast<std::uint32_t>(expectedRecords.size());
            if (source.kind == 0u) {
                expectedPlain.push_back(IndirectDrawCommand{
                    .vertexCount = source.count,
                    .instanceCount = 1u,
                    .firstVertex = source.first,
                    .firstInstance = 0u,
                });
                ++totalPlain;
            } else {
                const std::size_t base = expectedIndexed.size();
                expectedIndexed.resize(base + 5u, 0u);
                expectedIndexed[base + 0u] = source.count;
                expectedIndexed[base + 1u] = 1u;
                expectedIndexed[base + 2u] = source.first;
                expectedIndexed[base + 3u] = source.vertexOffset;
                expectedIndexed[base + 4u] = 0u;
                ++totalIndexed;
            }
            expectedRecords.push_back(makeObjectRecordFromSource(source, sourceIndex, localVisibleOrdinal,
                                                                 static_cast<std::uint32_t>(segmentIndex)));
        }
        const std::uint32_t expectedSegmentCount = static_cast<std::uint32_t>(expectedRecords.size());
        totalVisible += expectedSegmentCount;
        if (gpuCounts[kIndirectMultiCountHeader + segmentIndex] != expectedSegmentCount) {
            ++mismatch;
        }
        if (!expectedPlain.empty()) {
            const std::byte* gpuPlain = static_cast<const std::byte*>(cullSlot.sourcePlain.mapped) +
                                        static_cast<std::size_t>(segment.firstSource) * kPlainStride;
            mismatch += byteMismatch(gpuPlain, expectedPlain.data(),
                                     expectedPlain.size() * sizeof(IndirectDrawCommand));
        }
        if (!expectedIndexed.empty()) {
            const std::byte* gpuIndexed = static_cast<const std::byte*>(cullSlot.sourceIndexed.mapped) +
                                          static_cast<std::size_t>(segment.firstSource) * kIndexedStride;
            mismatch += byteMismatch(gpuIndexed, expectedIndexed.data(),
                                     expectedIndexed.size() * sizeof(std::uint32_t));
        }
        if (!expectedRecords.empty()) {
            const std::byte* gpuRecords = static_cast<const std::byte*>(cullSlot.records.mapped) +
                                          static_cast<std::size_t>(segment.firstSource) * kIndirectObjectRecordSize;
            mismatch += byteMismatch(gpuRecords, expectedRecords.data(),
                                     expectedRecords.size() * sizeof(IndirectObjectRecord));
        }
    }

    if (gpuCounts[0] != totalPlain) {
        ++mismatch;
    }
    if (gpuCounts[1] != totalIndexed) {
        ++mismatch;
    }
    if (gpuCounts[2] != totalVisible) {
        ++mismatch;
    }

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes,
                      "indirect multi verify failed: segments={} visible={} expectedVisible={} mismatchBytes={}",
                      segments.size(), gpuCounts[2], totalVisible, mismatch);
        ready_ = false;
        return;
    }

    ready_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes,
                     "indirect multi active: objects={} segments={} visible={} mismatchBytes=0",
                     sources.size(), segments.size(), totalVisible);
        logged_ = true;
    }
}

void IndirectGpuWriter::recordCompact(rhi::CommandEncoder& encoder, std::uint32_t slot,
                                      std::uint32_t count) const {
    encoder.setComputePipeline(compactPipeline_);
    encoder.bindDescriptorSet(compactSets_[slot]);
    encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&count, 1}));
    encoder.dispatch(1, 1, 1);
}

void IndirectGpuWriter::recordCull(rhi::CommandEncoder& encoder, std::uint32_t slot) const {
    const CullSlot& cullSlot = cullSlots_[slot];
    NXT_ASSERT_MSG(cullSlot.allocated, "GPU cull 슬롯이 할당되지 않았다.");
    NXT_ASSERT_MSG(pendingSegmentCount_ > 0u, "GPU cull 구간이 없다.");
    NXT_ASSERT_MSG(pendingMaxBlocksPerSegment_ > 0u, "GPU cull 블록이 없다.");
    GpuCullPushConstants constants{
        .viewProjection = pendingViewProjection_,
        .count = pendingCount_,
        .cullingEnabled = pendingCullingEnabled_ ? 1u : 0u,
        .multiIndirect = multiIndirect_ ? 1u : 0u,
        .stage = 0u,
    };
    encoder.setComputePipeline(cullPipeline_);
    encoder.bindDescriptorSet(cullSlot.set);

    const auto dispatchStage = [&](std::uint32_t stage, std::uint32_t groupCountX, std::uint32_t groupCountY) {
        constants.stage = stage;
        encoder.pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&constants, 1}));
        encoder.dispatch(groupCountX, groupCountY, 1u);
    };

    dispatchStage(0u, pendingMaxBlocksPerSegment_, pendingSegmentCount_);

    const rhi::BufferBarrier computeWriteToRead{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::ComputeShader,
        .destinationAccess = rhi::Access::ShaderRead,
    };
    encoder.bufferBarrier(cullSlot.blockSums.allocation.buffer, computeWriteToRead);
    encoder.bufferBarrier(cullSlot.sourceVisible.allocation.buffer, computeWriteToRead);

    dispatchStage(1u, pendingSegmentCount_, 1u);
    encoder.bufferBarrier(cullSlot.blockOffsets.allocation.buffer, computeWriteToRead);

    dispatchStage(2u, pendingMaxBlocksPerSegment_, pendingSegmentCount_);
}

std::uint32_t IndirectGpuWriter::recordCompute(rhi::CommandEncoder& encoder) const {
    if (!enabled_ || !pendingAsync_ || (pendingSlot_ == kInvalidIndirectSlot)) {
        return 0u;
    }
    std::uint32_t dispatches = 0u;
    if (gpuCull_ || multiIndirect_) {
        recordCull(encoder, pendingSlot_);
        dispatches = 3u;
    } else {
        recordCompact(encoder, pendingSlot_, pendingCount_);
        dispatches = 1u;
    }
    pendingAsync_ = false;
    return dispatches;
}

void IndirectGpuWriter::runVerifySync(std::uint32_t slot, bool cullPath) const {
    rhi::resetFence(device_, verifyFence_);
    rhi::beginCommandBuffer(device_, verifyCommandBuffer_);
    {
        auto encoder = rhi::CommandEncoder::create(device_, verifyCommandBuffer_);
        if (cullPath) {
            recordCull(*encoder, slot);
        } else {
            recordCompact(*encoder, slot, pendingCount_);
        }
    }
    rhi::endCommandBuffer(device_, verifyCommandBuffer_);
    rhi::submit(device_, verifyCommandBuffer_, verifyFence_);
    rhi::waitFence(device_, verifyFence_);
}

void IndirectGpuWriter::verifyCompact(const FrameContext& context, const IndirectBufferView& cpuPlainView,
                                      const IndirectBufferView& cpuIndexedView, std::uint32_t slot,
                                      std::span<const IndirectSource> sources) const {
    const std::uint64_t plainOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kPlainStride;
    const std::uint64_t indexedOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndexedStride;

    const std::uint32_t expectedPlain = cpuPlainView.valid() ? cpuPlainView.count : 0u;
    const std::uint32_t expectedIndexed = cpuIndexedView.valid() ? cpuIndexedView.count : 0u;
    std::uint32_t gpuPlainCount = 0;
    std::uint32_t gpuIndexedCount = 0;
    for (const IndirectSource& source : sources) {
        if (source.kind == 0u) {
            ++gpuPlainCount;
        } else {
            ++gpuIndexedCount;
        }
    }

    std::uint64_t mismatch = 0;
    if (gpuPlainCount != expectedPlain) {
        mismatch += 1;
    }
    if (gpuIndexedCount != expectedIndexed) {
        mismatch += 1;
    }

    const std::byte* gpuPlain = static_cast<const std::byte*>(plainBuffer_.mapped) + plainOffset;
    const std::byte* gpuIndexed = static_cast<const std::byte*>(indexedBuffer_.mapped) + indexedOffset;
    if ((expectedPlain > 0) && cpuPlainView.valid()) {
        mismatch += byteMismatch(gpuPlain, cpuPlainView.bytes.data(),
                                 static_cast<std::size_t>(expectedPlain) * kPlainStride);
    }
    if ((expectedIndexed > 0) && cpuIndexedView.valid()) {
        mismatch += byteMismatch(gpuIndexed, cpuIndexedView.bytes.data(),
                                 static_cast<std::size_t>(expectedIndexed) * kIndexedStride);
    }

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect gpu verify failed: plain={} indexed={} mismatchBytes={}",
                      gpuPlainCount, gpuIndexedCount, mismatch);
        ready_ = false;
        return;
    }

    ready_ = true;
    if (expectedPlain > 0) {
        drawView_ = IndirectGpuView{
            .buffer = plainBuffer_.allocation.buffer,
            .byteOffset = plainOffset,
            .stride = kPlainStride,
            .count = expectedPlain,
            .mode = IndirectDrawMode::NonIndexed,
        };
    }
    if (expectedIndexed > 0) {
        indexedDrawView_ = IndirectGpuView{
            .buffer = indexedBuffer_.allocation.buffer,
            .byteOffset = indexedOffset,
            .stride = kIndexedStride,
            .count = expectedIndexed,
            .mode = IndirectDrawMode::Indexed,
        };
    }
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes, "indirect gpu writer active: plain={} indexed={} mismatchBytes=0",
                     expectedPlain, expectedIndexed);
        logged_ = true;
    }
    (void)context;
}

void IndirectGpuWriter::verifyCull(const FrameContext& context, const World& world, const MeshRegistry& meshes,
                                   const std::vector<IndirectCullSource>& sources, std::uint32_t slot) const {
    (void)world;
    (void)meshes;
    const CullSlot& cullSlot = cullSlots_[slot];
    const math::Frustum worldFrustum = math::Frustum::fromViewProjection(context.projection * context.view);
    const math::Frustum clipFrustum = math::Frustum::clipSpace();

    std::vector<IndirectDrawCommand> expectedSourcePlain(sources.size());
    for (IndirectDrawCommand& command : expectedSourcePlain) {
        command.instanceCount = 0u;
    }
    std::vector<std::uint32_t> expectedSourceIndexed(sources.size() * 5u, 0u);
    std::vector<IndirectObjectRecord> expectedRecords;
    expectedRecords.reserve(sources.size());
    std::uint32_t expectedPlainCount = 0u;
    std::uint32_t expectedIndexedCount = 0u;

    for (std::size_t i = 0; i < sources.size(); ++i) {
        const IndirectCullSource& source = sources[i];
        const bool visible = sourceVisibleCpu(source, context.cullingEnabled, worldFrustum, clipFrustum);
        if (source.kind == 0u) {
            if (visible) {
                expectedSourcePlain[i] = IndirectDrawCommand{
                    .vertexCount = source.count,
                    .instanceCount = 1u,
                    .firstVertex = source.first,
                    .firstInstance = 0u,
                };
                ++expectedPlainCount;
            }
        } else if (visible) {
            const std::uint32_t base = static_cast<std::uint32_t>(i) * 5u;
            expectedSourceIndexed[base + 0u] = source.count;
            expectedSourceIndexed[base + 1u] = 1u;
            expectedSourceIndexed[base + 2u] = source.first;
            expectedSourceIndexed[base + 3u] = source.vertexOffset;
            expectedSourceIndexed[base + 4u] = 0u;
            ++expectedIndexedCount;
        }

        if (visible) {
            IndirectObjectRecord record{};
            record.transform = source.transform;
            record.baseColor = source.baseColor;
            record.params = source.params;
            record.indices = source.indices;
            record.meta = {source.kind, static_cast<std::uint32_t>(i),
                           static_cast<std::uint32_t>(expectedRecords.size()), 0u};
            expectedRecords.push_back(record);
        }
    }

    const auto* gpuCounts = static_cast<const std::uint32_t*>(cullSlot.counts.mapped);
    std::uint64_t mismatch = 0;
    if (gpuCounts[0] != expectedPlainCount) {
        mismatch += 1;
    }
    if (gpuCounts[1] != expectedIndexedCount) {
        mismatch += 1;
    }
    if (gpuCounts[2] != expectedRecords.size()) {
        mismatch += 1;
    }

    mismatch += byteMismatch(cullSlot.sourcePlain.mapped, expectedSourcePlain.data(),
                             expectedSourcePlain.size() * sizeof(IndirectDrawCommand));
    mismatch += byteMismatch(cullSlot.sourceIndexed.mapped, expectedSourceIndexed.data(),
                             expectedSourceIndexed.size() * sizeof(std::uint32_t));
    mismatch += byteMismatch(cullSlot.records.mapped, expectedRecords.data(),
                             expectedRecords.size() * sizeof(IndirectObjectRecord));

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes,
                      "indirect gpu cull verify failed: plain={} expectedPlain={} indexed={} expectedIndexed={} "
                      "visible={} expectedVisible={} mismatchBytes={}",
                      gpuCounts[0], expectedPlainCount, gpuCounts[1], expectedIndexedCount, gpuCounts[2],
                      expectedRecords.size(), mismatch);
        ready_ = false;
        return;
    }

    ready_ = true;
    if (!logged_) {
        NXT_LOG_INFO(Renderer, Passes,
                     "indirect gpu cull active: objects={} plain={} indexed={} visible={} mismatchBytes=0",
                     sources.size(), expectedPlainCount, expectedIndexedCount, expectedRecords.size());
        logged_ = true;
    }
}

void IndirectGpuWriter::recordBarrier(rhi::CommandEncoder& encoder) const {
    if (!ready_) {
        return;
    }

    const rhi::BufferBarrier barrier{
        .sourceStage = rhi::PipelineStage::ComputeShader,
        .sourceAccess = rhi::Access::ShaderWrite,
        .destinationStage = rhi::PipelineStage::DrawIndirect,
        .destinationAccess = rhi::Access::IndirectCommandRead,
    };

    if (multiIndirect_) {
        if (pendingSlot_ == kInvalidIndirectSlot) {
            return;
        }
        const CullSlot& cullSlot = cullSlots_[pendingSlot_];
        encoder.bufferBarrier(cullSlot.sourcePlain.allocation.buffer, barrier);
        encoder.bufferBarrier(cullSlot.sourceIndexed.allocation.buffer, barrier);
        encoder.bufferBarrier(cullSlot.counts.allocation.buffer, barrier);
        const rhi::BufferBarrier vertexReadBarrier{
            .sourceStage = rhi::PipelineStage::ComputeShader,
            .sourceAccess = rhi::Access::ShaderWrite,
            .destinationStage = rhi::PipelineStage::VertexShader,
            .destinationAccess = rhi::Access::ShaderRead,
        };
        encoder.bufferBarrier(cullSlot.records.allocation.buffer, vertexReadBarrier);
        return;
    }

    if (gpuCull_) {
        if (sourcePlainView_.valid()) {
            encoder.bufferBarrier(sourcePlainView_.buffer, barrier);
        }
        if (sourceIndexedView_.valid()) {
            encoder.bufferBarrier(sourceIndexedView_.buffer, barrier);
        }
        return;
    }

    if (drawView_.valid()) {
        encoder.bufferBarrier(drawView_.buffer, barrier);
    }
    if (indexedDrawView_.valid()) {
        encoder.bufferBarrier(indexedDrawView_.buffer, barrier);
    }
}

void IndirectGpuWriter::destroy() noexcept {
    if (destroyed_) {
        return;
    }
    destroyed_ = true;
    if (!enabled_) {
        if (recordPool_.valid()) {
            rhi::destroyDescriptorPool(device_, recordPool_);
            recordPool_ = {};
        }
        if (objectRecordLayout_.valid()) {
            rhi::destroyDescriptorSetLayout(device_, objectRecordLayout_);
            objectRecordLayout_ = {};
        }
        return;
    }

    if (verifyFence_.valid()) {
        rhi::destroyFence(device_, verifyFence_);
        verifyFence_ = {};
    }
    if (verifyCommandBuffer_.valid()) {
        rhi::destroyCommandBuffer(device_, verifyCommandBuffer_);
        verifyCommandBuffer_ = {};
    }

    if (gpuCull_ || multiIndirect_) {
        for (CullSlot& slot : cullSlots_) {
            destroyCullSlot(slot);
        }
        if (cullPipeline_.valid()) {
            rhi::destroyComputePipeline(device_, cullPipeline_);
            cullPipeline_ = {};
        }
        if (cullPool_.valid()) {
            rhi::destroyDescriptorPool(device_, cullPool_);
            cullPool_ = {};
        }
        if (cullSetLayout_.valid()) {
            rhi::destroyDescriptorSetLayout(device_, cullSetLayout_);
            cullSetLayout_ = {};
        }
        if (cullShader_.valid()) {
            rhi::destroyShader(device_, cullShader_);
            cullShader_ = {};
        }
    } else {
        for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
            if (compactSets_[i].valid()) {
                rhi::freeDescriptorSet(device_, compactPool_, compactSets_[i]);
                compactSets_[i] = {};
            }
        }
        if (compactPipeline_.valid()) {
            rhi::destroyComputePipeline(device_, compactPipeline_);
            compactPipeline_ = {};
        }
        if (compactPool_.valid()) {
            rhi::destroyDescriptorPool(device_, compactPool_);
            compactPool_ = {};
        }
        if (compactSetLayout_.valid()) {
            rhi::destroyDescriptorSetLayout(device_, compactSetLayout_);
            compactSetLayout_ = {};
        }
        if (compactShader_.valid()) {
            rhi::destroyShader(device_, compactShader_);
            compactShader_ = {};
        }
        destroyMapped(sourceBuffer_);
        destroyMapped(plainBuffer_);
        destroyMapped(indexedBuffer_);
    }

    if (recordPool_.valid()) {
        rhi::destroyDescriptorPool(device_, recordPool_);
        recordPool_ = {};
    }
    if (objectRecordLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, objectRecordLayout_);
        objectRecordLayout_ = {};
    }

    drawView_ = {};
    indexedDrawView_ = {};
    sourcePlainView_ = {};
    sourceIndexedView_ = {};
    multiPlainView_ = {};
    multiIndexedView_ = {};
    multiCountBuffer_ = {};
    multiRecordSet_ = {};
    multiSegments_.clear();
    ready_ = false;
    pendingAsync_ = false;
}

} // namespace nxt::renderer
