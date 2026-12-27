#include <array>
#include <cstring>
#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/diagnostics/log.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/indirect/indirect_gpu_writer.hpp>
#include <nxt/renderer/mesh/mesh_registry.hpp>
#include <nxt/renderer/world/world.hpp>
#include <vector>

namespace nxt::renderer {

namespace {

constexpr std::uint32_t kMaxSources = kMaxIndirectDrawsPerFrame;
constexpr std::uint32_t kPlainStride = kIndirectDrawCommandSize;
constexpr std::uint32_t kIndexedStride = kIndirectIndexedDrawCommandSize;

} // namespace

IndirectGpuWriter::IndirectGpuWriter(const rhi::Device& device, bool enabled,
                                     std::span<const std::uint32_t> computeShader)
    : device_(device), enabled_(enabled && !computeShader.empty()) {
    if (!enabled_) {
        return;
    }

    shader_ = rhi::createShader(device_, computeShader);

    // binding 0 = Source 배열, 1 = 비인덱스 인수, 2 = 인덱스 인수이다.
    const std::array<rhi::DescriptorBinding, 3> bindings{{
        {.binding = 0, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 1, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
        {.binding = 2, .type = rhi::DescriptorType::StorageBuffer, .stage = rhi::ShaderStage::Compute, .count = 1},
    }};
    setLayout_ = rhi::createDescriptorSetLayout(device_, rhi::DescriptorSetLayoutDesc{.bindings = bindings});
    pool_ = rhi::createDescriptorPool(device_, rhi::DescriptorPoolDesc{
                                                   .maxSets = kIndirectBufferFrameSlots,
                                                   .storageBuffers = kIndirectBufferFrameSlots * 3u,
                                               });

    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        sets_[i] = rhi::allocateDescriptorSet(device_, pool_, setLayout_);
    }

    // 셰이더의 push constant count 하나로 이번 프레임 입력 수를 넘긴다.
    const rhi::PushConstantRange pushRange{
        .stage = rhi::ShaderStage::Compute,
        .offset = 0,
        .size = 4,
    };
    const rhi::ComputePipelineDesc pipelineDesc{
        .computeShader = shader_,
        .pushConstants = std::span{&pushRange, 1},
        .descriptorSetLayouts = std::span{&setLayout_, 1},
    };
    pipeline_ = rhi::createComputePipeline(device_, pipelineDesc);

    // 5-B3 측정용이라 세 버퍼 모두 host-visible coherent 메모리에 매핑한다.
    const std::uint64_t sourceTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kIndirectSourceSize;
    const std::uint64_t plainTotal = static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kPlainStride;
    const std::uint64_t indexedTotal =
        static_cast<std::uint64_t>(kIndirectBufferFrameSlots) * kMaxSources * kIndexedStride;

    sourceBuffer_.allocation = rhi::createBuffer(device_, rhi::BufferDesc{
                                                              .size = sourceTotal,
                                                              .usage = rhi::BufferUsage::Storage,
                                                          });
    sourceBuffer_.mapped =
        rhi::mapMemory(device_, sourceBuffer_.allocation.memory, 0, static_cast<std::size_t>(sourceTotal));

    plainBuffer_.allocation =
        rhi::createBuffer(device_, rhi::BufferDesc{
                                       .size = plainTotal,
                                       .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect,
                                   });
    plainBuffer_.mapped =
        rhi::mapMemory(device_, plainBuffer_.allocation.memory, 0, static_cast<std::size_t>(plainTotal));

    indexedBuffer_.allocation =
        rhi::createBuffer(device_, rhi::BufferDesc{
                                       .size = indexedTotal,
                                       .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::Indirect,
                                   });
    indexedBuffer_.mapped =
        rhi::mapMemory(device_, indexedBuffer_.allocation.memory, 0, static_cast<std::size_t>(indexedTotal));

    const std::uint64_t sourceSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kIndirectSourceSize;
    const std::uint64_t plainSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kPlainStride;
    const std::uint64_t indexedSlotBytes = static_cast<std::uint64_t>(kMaxSources) * kIndexedStride;

    // 프레임 슬롯마다 set 하나를 두고 자기 슬롯의 세 버퍼 구간만 묶는다.
    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        rhi::updateStorageBuffer(device_, sets_[i], 0, sourceBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * sourceSlotBytes, sourceSlotBytes);
        rhi::updateStorageBuffer(device_, sets_[i], 1, plainBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * plainSlotBytes, plainSlotBytes);
        rhi::updateStorageBuffer(device_, sets_[i], 2, indexedBuffer_.allocation.buffer,
                                 static_cast<std::uint64_t>(i) * indexedSlotBytes, indexedSlotBytes);
    }

    commandBuffer_ = rhi::createCommandBuffer(device_);
    fence_ = rhi::createFence(device_);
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

void IndirectGpuWriter::prepare(const FrameContext& context, const MeshRegistry& meshes, const IndirectBuffer& cpuPlain,
                                const IndirectBuffer& cpuIndexed) const {
    drawView_ = {};
    indexedDrawView_ = {};
    ready_ = false;
    mismatchBytes_ = 0;

    if (!enabled_ || !context.indirect || context.drawList.empty()) {
        return;
    }
    if (context.drawList.size() > kMaxSources) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect gpu writer capacity exceeded: draws={} max={}",
                      context.drawList.size(), kMaxSources);
        return;
    }

    // CPU 경로와 같은 순서·같은 필드 규칙으로 입력 Source를 만든다.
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
            source.kind = 0;
            source.count = entry->draw.vertexCount;
            source.first = entry->draw.firstVertex;
        } else {
            source.kind = 0u;
            source.count = 3u;
            source.first = 0u;
        }
        sources.push_back(source);
    }

    const std::uint32_t slot = indirectBufferSlot(context.frameIndex, kIndirectBufferFrameSlots);
    if (slot == kInvalidIndirectSlot) {
        return;
    }

    const std::uint64_t sourceOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndirectSourceSize;
    const std::uint64_t plainOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kPlainStride;
    const std::uint64_t indexedOffset = static_cast<std::uint64_t>(slot) * kMaxSources * kIndexedStride;
    std::memcpy(static_cast<std::byte*>(sourceBuffer_.mapped) + sourceOffset, sources.data(),
                sources.size() * sizeof(IndirectSource));

    const std::uint32_t count = static_cast<std::uint32_t>(sources.size());

    // 5-B3는 측정용 동기 제출이다. 전용 command buffer에 compute를 기록하고 fence를 기다린다.
    rhi::resetFence(device_, fence_);
    rhi::beginCommandBuffer(device_, commandBuffer_);
    {
        auto encoder = rhi::CommandEncoder::create(device_, commandBuffer_);
        encoder->setComputePipeline(pipeline_);
        encoder->bindDescriptorSet(sets_[slot]);
        encoder->pushConstants(rhi::ShaderStage::Compute, std::as_bytes(std::span{&count, 1}));
        encoder->dispatch(1, 1, 1);
    }
    rhi::endCommandBuffer(device_, commandBuffer_);
    rhi::submit(device_, commandBuffer_, fence_);
    rhi::waitFence(device_, fence_);

    const IndirectBufferView cpuPlainView = cpuPlain.viewFor(context.frameIndex);
    const IndirectBufferView cpuIndexedView = cpuIndexed.viewFor(context.frameIndex);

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
        const std::size_t bytes = static_cast<std::size_t>(expectedPlain) * kPlainStride;
        if (std::memcmp(gpuPlain, cpuPlainView.bytes.data(), bytes) != 0) {
            mismatch += static_cast<std::uint64_t>(bytes);
        }
    }
    if ((expectedIndexed > 0) && cpuIndexedView.valid()) {
        const std::size_t bytes = static_cast<std::size_t>(expectedIndexed) * kIndexedStride;
        if (std::memcmp(gpuIndexed, cpuIndexedView.bytes.data(), bytes) != 0) {
            mismatch += static_cast<std::uint64_t>(bytes);
        }
    }

    mismatchBytes_ = mismatch;
    ++verifiedFrames_;
    if (mismatch != 0) {
        NXT_LOG_ERROR(Renderer, Passes, "indirect gpu verify failed: plain={} indexed={} mismatchBytes={}",
                      gpuPlainCount, gpuIndexedCount, mismatch);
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
        NXT_LOG_INFO(Renderer, Passes, "indirect gpu writer active: plain={} indexed={} mismatchBytes=0", expectedPlain,
                     expectedIndexed);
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
        return;
    }

    for (std::uint32_t i = 0; i < kIndirectBufferFrameSlots; ++i) {
        if (sets_[i].valid()) {
            rhi::freeDescriptorSet(device_, pool_, sets_[i]);
            sets_[i] = {};
        }
    }
    if (pipeline_.valid()) {
        rhi::destroyComputePipeline(device_, pipeline_);
        pipeline_ = {};
    }
    if (fence_.valid()) {
        rhi::destroyFence(device_, fence_);
        fence_ = {};
    }
    if (commandBuffer_.valid()) {
        rhi::destroyCommandBuffer(device_, commandBuffer_);
        commandBuffer_ = {};
    }
    destroyMapped(sourceBuffer_);
    destroyMapped(plainBuffer_);
    destroyMapped(indexedBuffer_);
    if (pool_.valid()) {
        rhi::destroyDescriptorPool(device_, pool_);
        pool_ = {};
    }
    if (setLayout_.valid()) {
        rhi::destroyDescriptorSetLayout(device_, setLayout_);
        setLayout_ = {};
    }
    if (shader_.valid()) {
        rhi::destroyShader(device_, shader_);
        shader_ = {};
    }

    drawView_ = {};
    indexedDrawView_ = {};
    ready_ = false;
}

} // namespace nxt::renderer
