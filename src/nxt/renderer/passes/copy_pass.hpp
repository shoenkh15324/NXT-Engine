#pragma once

#include <cstddef>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/renderer/graph/render_graph.hpp>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief offscreen 색을 화면 이미지로 옮기는 fullscreen 카피 패스이다 (4-A4).
 *
 * 셰이딩이 없는 패스다. 씬 패스가 transient offscreen 이미지에 그린 결과를
 * 같은 크기의 swapchain 이미지로 image copy 한 번으로 옮긴다. 그러면 그래프만으로
 * 패스가 자원을 통해 연결되는 경로를 증명할 수 있다 — 셰이딩은 바꾸지 않는다.
 *
 * 그래프 선언은 원본을 TransferSrc로 읽고 대상을 TransferDst로 쓰는 것이다.
 * 실제 layout 전이는 그래프 실행 배리어가 맡고, 이 패스는 전이된 이미지 사이를
 * blit만 기록한다. 상태가 없어 패스 객체에는 아무것도 소유하지 않는다.
 *
 * @note Thread safety: 상태를 소유하지 않으므로 어디서 불러도 안전하지만,
 *       기록은 다른 패스와 같은 렌더 스레드에서 한다.
 */
class CopyPass {
public:
    /**
     * @brief 이 패스를 그래프 노드로 선언한다.
     *
     * @param[in] callback 실행 때 호출할 기록 콜백이다.
     * @return 선언된 패스 인덱스이다.
     */
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef source, ResourceRef destination,
                        PassCallback callback) const;

    /**
     * @brief 원본 이미지 전체를 대상 이미지 전체로 복사한다. 크기는 같아야 한다.
     *
     * @param[in] source      원본 이미지. TransferSrcOptimal로 전이돼 있어야 한다.
     * @param[in] destination 대상 이미지. TransferDstOptimal로 전이돼 있어야 한다.
     * @param[in] extent      복사 크기이다. 두 이미지의 크기와 같다.
     */
    void record(rhi::CommandEncoder& encoder, rhi::Image source, rhi::Image destination,
                rhi::Extent2D extent) const;
};

} // namespace nxt::renderer
