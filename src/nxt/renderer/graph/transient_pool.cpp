#include <cstddef>
#include <cstdint>
#include <nxt/renderer/graph/transient_pool.hpp>
#include <utility>

namespace nxt::renderer {

namespace {

struct UsageMapping {
    rhi::ImageLayout layout{rhi::ImageLayout::Undefined};
    rhi::PipelineStage stage{rhi::PipelineStage::None};
    rhi::Access access{rhi::Access::None};
};

[[nodiscard]]
UsageMapping mappingFor(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::ColorAttachment:
            return {.layout = rhi::ImageLayout::ColorAttachmentOptimal,
                    .stage = rhi::PipelineStage::ColorAttachmentOutput,
                    .access = rhi::Access::ColorAttachmentWrite};
        case ResourceUsage::DepthRead:
            return {.layout = rhi::ImageLayout::DepthStencilAttachmentOptimal,
                    .stage = rhi::PipelineStage::LateFragmentTests,
                    .access = rhi::Access::DepthStencilAttachmentRead};
        case ResourceUsage::DepthWrite:
            return {.layout = rhi::ImageLayout::DepthStencilAttachmentOptimal,
                    .stage = rhi::PipelineStage::LateFragmentTests,
                    .access = rhi::Access::DepthStencilAttachmentWrite};
        case ResourceUsage::Sampled:
            return {.layout = rhi::ImageLayout::ShaderReadOnlyOptimal,
                    .stage = rhi::PipelineStage::FragmentShader,
                    .access = rhi::Access::ShaderRead};
        case ResourceUsage::TransferSrc:
            return {.layout = rhi::ImageLayout::TransferSrcOptimal,
                    .stage = rhi::PipelineStage::Transfer,
                    .access = rhi::Access::TransferRead};
        case ResourceUsage::TransferDst:
            return {.layout = rhi::ImageLayout::TransferDstOptimal,
                    .stage = rhi::PipelineStage::Transfer,
                    .access = rhi::Access::TransferWrite};
        case ResourceUsage::StorageRead:
            return {.layout = rhi::ImageLayout::General,
                    .stage = rhi::PipelineStage::ComputeShader,
                    .access = rhi::Access::ShaderRead};
        case ResourceUsage::StorageWrite:
            return {.layout = rhi::ImageLayout::General,
                    .stage = rhi::PipelineStage::ComputeShader,
                    .access = rhi::Access::ShaderWrite};
        case ResourceUsage::Present:
            // present 대기는 파이프라인 단계가 아니므로 BottomOfPipe로 경계를 삼는다.
            // acquire semaphore가 이미지를 넘긴 뒤·제시 semaphore가 받아 가기 전이라
            // 앞뒤 접근을 모두 끝낸 뒤에 layout이 바뀌면 된다.
            return {.layout = rhi::ImageLayout::PresentSrc,
                    .stage = rhi::PipelineStage::BottomOfPipe,
                    .access = rhi::Access::None};
        case ResourceUsage::Undefined:
            // 한 번도 기록하지 않은 이미지다. Undefined layout에서 TopOfPipe로 시작한다 (5-D3).
            return {.layout = rhi::ImageLayout::Undefined,
                    .stage = rhi::PipelineStage::TopOfPipe,
                    .access = rhi::Access::None};
    }
    return {};
}

[[nodiscard]]
std::uint32_t bytesPerPixel(rhi::Format format) noexcept {
    switch (format) {
        case rhi::Format::R32G32B32Sfloat:
            return 12;
        case rhi::Format::R32G32B32A32Sfloat:
            return 16;
        case rhi::Format::R32G32Sfloat:
            return 8;
        default:
            return 4;
    }
}

} // namespace

rhi::ImageUsage imageUsageFlags(ResourceUsage usage) noexcept {
    switch (usage) {
        case ResourceUsage::ColorAttachment:
            return rhi::ImageUsage::ColorAttachment;
        case ResourceUsage::DepthRead:
        case ResourceUsage::DepthWrite:
            return rhi::ImageUsage::DepthStencilAttachment;
        case ResourceUsage::Sampled:
            return rhi::ImageUsage::Sampled;
        case ResourceUsage::TransferSrc:
            return rhi::ImageUsage::TransferSrc;
        case ResourceUsage::TransferDst:
            return rhi::ImageUsage::TransferDst;
        case ResourceUsage::StorageRead:
        case ResourceUsage::StorageWrite:
            return rhi::ImageUsage::Storage;
        case ResourceUsage::Present:
            // 패스 접근이 아니라 프레임 경계 상태라 이미지 용도를 만들지 않는다.
            return rhi::ImageUsage::None;
        case ResourceUsage::Undefined:
            // 패스 접근이 아니라 프레임 경계 상태라 이미지 용도를 만들지 않는다 (5-D3).
            return rhi::ImageUsage::None;
    }
    return rhi::ImageUsage::None;
}

rhi::ImageUsage imageUsageFlagsFor(std::span<const ResourceUsage> usages) noexcept {
    rhi::ImageUsage flags = rhi::ImageUsage::None;
    for (const ResourceUsage usage : usages) {
        flags |= imageUsageFlags(usage);
    }
    return flags;
}

std::uint64_t estimateTransientBytes(rhi::Format format, rhi::Extent2D extent, std::uint32_t mipLevels,
                                     std::uint32_t arrayLayers) noexcept {
    const std::uint32_t texelBytes = bytesPerPixel(format);
    std::uint64_t total = 0;
    std::uint64_t width = extent.width;
    std::uint64_t height = extent.height;
    for (std::uint32_t level = 0; level < mipLevels; ++level) {
        total += width * height * texelBytes;
        if (width > 1) {
            width /= 2;
        }
        if (height > 1) {
            height /= 2;
        }
    }
    const std::uint32_t layers = (arrayLayers == 0) ? 1u : arrayLayers;
    return total * static_cast<std::uint64_t>(layers);
}

void recordImageBarrier(rhi::CommandEncoder& encoder, rhi::Image image, const BarrierStep& step,
                        std::uint32_t mipLevels, std::uint32_t arrayLayers, bool computeQueue) {
    rhi::ImageBarrier barrier{};
    if (step.from.has_value()) {
        const UsageMapping source = mappingFor(*step.from);
        barrier.oldLayout = source.layout;
        barrier.sourceStage = source.stage;
        barrier.sourceAccess = source.access;
        if (*step.from == ResourceUsage::Present) {
            // 프레임 시작의 swapchain 이미지는 아직 한 번도 제시되지 않았을 수 있어
            // layout이 보장되지 않는다. 이전 내용을 어차피 전부 덮어쓰므로
            // PresentSrc를 요구하지 않고 Undefined에서 시작하는 전이로 기록한다.
            barrier.oldLayout = rhi::ImageLayout::Undefined;
            barrier.sourceStage = rhi::PipelineStage::TopOfPipe;
            barrier.sourceAccess = rhi::Access::None;
        }
    } else {
        barrier.oldLayout = rhi::ImageLayout::Undefined;
        barrier.sourceStage = rhi::PipelineStage::TopOfPipe;
        barrier.sourceAccess = rhi::Access::None;
    }

    const UsageMapping destination = mappingFor(step.to);
    barrier.newLayout = destination.layout;
    barrier.destinationStage = destination.stage;
    barrier.destinationAccess = destination.access;
    barrier.baseMipLevel = 0;
    barrier.mipLevelCount = (mipLevels == 0) ? 1 : mipLevels;
    barrier.baseArrayLayer = 0;
    barrier.layerCount = (arrayLayers == 0) ? 1 : arrayLayers;

    // compute 전용 큐는 그래픽스 전용 stage를 src/dst mask에 넣을 수 없다.
    // 이전 프레임의 그래픽스 접근은 프레임 fence로 완료된 뒤이므로 layout 전이만
    // compute stage에서 수행한다.
    if (computeQueue) {
        const auto supportedOnCompute = [](rhi::PipelineStage stage) noexcept {
            return (stage == rhi::PipelineStage::TopOfPipe) || (stage == rhi::PipelineStage::Transfer) ||
                   (stage == rhi::PipelineStage::ComputeShader) || (stage == rhi::PipelineStage::BottomOfPipe) ||
                   (stage == rhi::PipelineStage::None);
        };
        if (!supportedOnCompute(barrier.sourceStage)) {
            barrier.sourceStage = rhi::PipelineStage::ComputeShader;
            barrier.sourceAccess = rhi::Access::None;
        }
        if (!supportedOnCompute(barrier.destinationStage)) {
            barrier.destinationStage = rhi::PipelineStage::ComputeShader;
        }
    }

    // 깊이를 건드리는 전이는 깊이 측면으로 기록한다. 색 측면으로 걸면
    // 깊이 형식 이미지에서 검증 오류가 난다.
    const auto isDepthUsage = [](ResourceUsage usage) noexcept {
        return (usage == ResourceUsage::DepthRead) || (usage == ResourceUsage::DepthWrite);
    };
    if (isDepthUsage(step.to) || (step.from.has_value() && isDepthUsage(*step.from))) {
        barrier.aspect = rhi::ImageAspect::Depth;
    }

    encoder.imageBarrier(image, barrier);
}

TransientPool::TransientPool(CreateFunction create, DestroyFunction destroy)
    : create_{std::move(create)}, destroy_{std::move(destroy)} {}

TransientAllocation& TransientPool::acquire(const TransientPoolKey& key) {
    for (Entry& entry : entries_) {
        if (!entry.checkedOut && (entry.key == key)) {
            entry.checkedOut = true;
            checkedOutCount_ += 1;
            return entry.allocation;
        }
    }

    Entry entry{};
    entry.key = key;
    entry.allocation = create_(key);
    entry.checkedOut = true;
    entry.estimatedBytes = estimateTransientBytes(key.format, key.extent, key.mipLevels, key.arrayLayers);
    entries_.push_back(std::move(entry));
    createdCount_ += 1;
    checkedOutCount_ += 1;
    return entries_.back().allocation;
}

void TransientPool::releaseAll() noexcept {
    for (Entry& entry : entries_) {
        entry.checkedOut = false;
    }
    checkedOutCount_ = 0;
}

void TransientPool::destroyAll() {
    for (Entry& entry : entries_) {
        if (destroy_) {
            destroy_(entry.allocation);
        }
        entry.allocation = {};
        entry.checkedOut = false;
    }
    entries_.clear();
    checkedOutCount_ = 0;
}

std::size_t TransientPool::createdCount() const noexcept {
    return createdCount_;
}

std::size_t TransientPool::checkedOutCount() const noexcept {
    return checkedOutCount_;
}

std::size_t TransientPool::cachedCount() const noexcept {
    return entries_.size();
}

std::uint64_t TransientPool::cachedBytes() const noexcept {
    std::uint64_t total = 0;
    for (const Entry& entry : entries_) {
        total += entry.estimatedBytes;
    }
    return total;
}

} // namespace nxt::renderer
