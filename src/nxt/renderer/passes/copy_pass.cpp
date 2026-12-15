#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/renderer/passes/copy_pass.hpp>
#include <utility>

namespace nxt::renderer {

std::size_t CopyPass::declare(RenderGraph& graph, ResourceRef source, ResourceRef destination,
                              PassCallback callback) const {
    return graph.addPass(PassDesc{
        .name = "copy",
        .reads = {ResourceAccess{.resource = source, .usage = ResourceUsage::TransferSrc}},
        .writes = {ResourceAccess{.resource = destination, .usage = ResourceUsage::TransferDst}},
        .callback = std::move(callback),
    });
}

void CopyPass::record(rhi::CommandEncoder& encoder, rhi::Image source, rhi::Image destination,
                      rhi::Extent2D extent) const {
    NXT_ASSERT_MSG(source.valid(), "유효하지 않은 source image를 카피하려 했다.");
    NXT_ASSERT_MSG(destination.valid(), "유효하지 않은 destination image로 카피하려 했다.");
    NXT_ASSERT_MSG((extent.width > 0) && (extent.height > 0), "카피 크기가 0이다.");

    // 크기가 같아 필터가 필요 없으므로 blit이 아닌 copyImage로 옮긴다.
    // 스케일링이 필요해지면 blitImage로 바꾼다.
    encoder.copyImage(rhi::ImageCopy{
        .source = source,
        .sourceLayout = rhi::ImageLayout::TransferSrcOptimal,
        .destination = destination,
        .destinationLayout = rhi::ImageLayout::TransferDstOptimal,
        .extent = extent,
    });
}

} // namespace nxt::renderer
