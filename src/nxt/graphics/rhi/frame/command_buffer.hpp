#pragma once

#include <cstddef>
#include <memory>
#include <nxt/graphics/rhi/common/enums.hpp>
#include <nxt/graphics/rhi/common/handle.hpp>
#include <nxt/graphics/rhi/core/device.hpp>
#include <nxt/graphics/rhi/frame/fence.hpp>
#include <nxt/graphics/rhi/frame/query.hpp>
#include <nxt/graphics/rhi/frame/semaphore.hpp>
#include <nxt/graphics/rhi/frame/swapchain.hpp>
#include <nxt/graphics/rhi/resource/buffer.hpp>
#include <nxt/graphics/rhi/resource/descriptor.hpp>
#include <nxt/graphics/rhi/resource/image.hpp>
#include <nxt/graphics/rhi/resource/pipeline.hpp>
#include <span>

namespace nxt::graphics::rhi {

class Device;

/// @brief CommandBuffer를 다른 종류의 리소스와 구분하기 위한 빈 태그이다.
struct CommandBufferTag {};

/**
 * @brief GPU에 올릴 명령 목록이다.
 *
 * beginCommandBuffer()로 기록을 열고, 그 사이에 그릴 내용을 기록한 뒤,
 * endCommandBuffer()로 닫고 submit()으로 큐에 올린다 (rhi.md §8).
 *
 * 프레임 레인마다 하나씩 둔다. 프레임 레인 수가 swapchain 이미지 개수이므로
 * (frame.md §5) 그 수만큼 만들고 매 프레임 같은 것을 다시 기록한다.
 *
 * @note 값 핸들이다. 프레임 레인 수만큼 배열로 들고 다니는 쪽이 unique_ptr 배열보다
 *       단순하다 (phase0.md "RHI 타입은 두 패턴"). 커맨드 버퍼를 꺼내는 command
 *       pool은 디바이스가 하나 소유한다 — 스레드도 큐도 하나뿐이라 pool을 나눌
 *       이유가 없다 (rhi.md §8).
 * @note 소유권이 없다. 해제는 destroyCommandBuffer()가 하고, GPU가 아직 읽는 중이면
 *       안 되므로 프레임 경계에서 부른다 (rhi.md §9).
 */
using CommandBuffer = ResourceHandle<CommandBufferTag>;

/**
 * @brief buffer 사이에서 복사할 구간이다.
 *
 * offset과 size는 4바이트 배수여야 한다 (vkCmdCopyBuffer 계약)
 */
struct BufferCopy {
    /// @brief 원본 buffer 안의 시작 바이트이다.
    std::uint64_t srcOffset = 0;

    /// @brief 대상 buffer 안의 시작 바이트이다.
    std::uint64_t dstOffset = 0;

    /// @brief 복사할 바이트 수이다. 0이면 안 된다.
    std::uint64_t size = 0;
};

/**
 * @brief 한 draw에 함께 넘길 push constant 바이트 묶음이다.
 */
struct DrawPushConstants {
    /// @brief push constant를 읽는 셰이더 단계이다.
    ShaderStage stage{ShaderStage::VertexFragment};

    /// @brief 기록할 바이트 배열이다. 비어 있으면 push하지 않는다.
    std::span<const std::byte> data{};
};

/**
 * @brief 다중 draw 번들의 비인덱스 draw 하나이다.
 */
struct DrawCommand {
    std::uint32_t vertexCount{0};
    std::uint32_t instanceCount{1};
    std::uint32_t firstVertex{0};
    std::uint32_t firstInstance{0};
    DrawPushConstants pushConstants{};
};

/**
 * @brief 다중 draw 번들의 인덱스 draw 하나이다.
 */
struct DrawIndexedCommand {
    std::uint32_t indexCount{0};
    std::uint32_t instanceCount{1};
    std::uint32_t firstIndex{0};
    std::uint32_t vertexOffset{0};
    std::uint32_t firstInstance{0};
    DrawPushConstants pushConstants{};
};

/**
 * @brief buffer의 픽셀을 image의 한 밉으로 복사하는 영역이다.
 *
 * bufferRowLength와 bufferImageHeight가 0이면 데이터가 밉 크기에 맞춰
 * 빈틈없이 채워졌다고 본다. 2-B2는 CpuImage의 행 우선 RGBA8 데이터를 그대로
 * 올리므로 둘 다 0을 쓴다. 6-B1의 3D 볼륨 복사도 x가 가장 빠르고 y, z 슬라이스
 * 순서로 빈틈없이 채운 buffer를 그대로 올린다.
 */
struct BufferImageCopy {
    /// @brief 원본 buffer 안의 시작 바이트이다. 4바이트 배수여야 한다.
    std::uint64_t bufferOffset = 0;

    /// @brief 한 행의 텍셀 수이다. 0이면 imageExtent.width로 본다.
    std::uint32_t bufferRowLength = 0;

    /// @brief 한 이미지의 행 수이다. 0이면 imageExtent.height로 본다.
    std::uint32_t bufferImageHeight = 0;

    /// @brief 복사 대상 밉 단계이다.
    std::uint32_t mipLevel = 0;

    /// @brief 대상 이미지 안의 시작 위치이다. 3D 이미지는 z를 쓴다.
    Offset3D imageOffset{};

    /// @brief 복사할 픽셀 크기이다. 0이면 안 된다. 2D 이미지는 depth가 1이다.
    Extent3D imageExtent;

    /// @brief 복사 대상의 시작 배열 레이어이다. 3D 이미지는 0이어야 한다.
    std::uint32_t baseArrayLayer = 0;

    /// @brief 복사할 배열 레이어 수이다. 1 이상이어야 한다. 3D 이미지는 1이다.
    std::uint32_t layerCount = 1;
};

/**
 * @brief image의 한 밉 범위에 실행·메모리 의존성을 만든다.
 *
 * oldLayout이 Undefined인 첫 전이는 sourceStage = TopOfPipe,
 * sourceAccess = None을 쓴다. 2-B2는 색 이미지만 다루므로 aspect는 항상 color다.
 * 3D 볼륨 이미지는 layerCount=1이 이미지 전체 깊이를 덮는다.
 */
struct ImageBarrier {
    /// @brief 전이 전 layout이다.
    ImageLayout oldLayout = ImageLayout::Undefined;

    /// @brief 전이 후 layout이다.
    ImageLayout newLayout = ImageLayout::Undefined;

    /// @brief 이전 명령의 단계이다.
    PipelineStage sourceStage = PipelineStage::None;

    /// @brief 이전 명령의 접근이다.
    Access sourceAccess = Access::None;

    /// @brief 이후 명령의 단계이다.
    PipelineStage destinationStage = PipelineStage::None;

    /// @brief 이후 명령의 접근이다.
    Access destinationAccess = Access::None;

    /// @brief 전이가 다루는 측면이다. 기본값은 색이다.
    ImageAspect aspect = ImageAspect::Color;

    /// @brief 전이를 시작하는 밉 단계이다.
    std::uint32_t baseMipLevel = 0;

    /// @brief 전이할 밉 단계 수이다. 1 이상이어야 한다.
    std::uint32_t mipLevelCount = 1;

    /// @brief 전이가 시작하는 배열 레이어이다.
    std::uint32_t baseArrayLayer = 0;

    /// @brief 전이할 배열 레이어 수이다. 1 이상이어야 한다.
    std::uint32_t layerCount = 1;
};

/**
 * @brief buffer 하나에 실행·메모리 의존성을 만드는 구간이다.
 */
struct BufferBarrier {
    /// @brief 이전 명령의 단계이다.
    PipelineStage sourceStage = PipelineStage::None;

    /// @brief 이전 명령의 접근이다.
    Access sourceAccess = Access::None;

    /// @brief 이후 명령의 단계이다.
    PipelineStage destinationStage = PipelineStage::None;

    /// @brief 이후 명령의 접근이다.
    Access destinationAccess = Access::None;
};

/**
 * @brief 한 밉을 다음 밉으로 확대·축소 복사하는 영역이다.
 *
 * 2-B2는 같은 이미지의 level N-1을 level N으로 blit해 mipmap을 만든다.
 * offset은 항상 (0,0)-(extent)이고 filter는 linear다.
 */
struct ImageBlit {
    /// @brief 원본 이미지이다.
    Image source;

    /// @brief 원본 image의 현재 layout이다.
    ImageLayout sourceLayout = ImageLayout::TransferSrcOptimal;

    /// @brief 원본 밉 단계이다.
    std::uint32_t sourceMipLevel = 0;

    /// @brief 원본으로 읽을 크기이다.
    Extent2D sourceExtent;

    /// @brief 대상 이미지이다.
    Image destination;

    /// @brief 대상 image의 현재 layout이다.
    ImageLayout destinationLayout = ImageLayout::TransferDstOptimal;

    /// @brief 대상 밉 단계이다.
    std::uint32_t destinationMipLevel = 0;

    /// @brief 대상으로 쓸 크기이다.
    Extent2D destinationExtent;
};

/**
 * @brief image의 한 밉을 같은 크기로 그대로 복사하는 영역이다.
 *
 * 필터가 없으므로 크기가 같아야 한다. 4-A4의 fullscreen 카피 패스가 offscreen
 * 색을 swapchain 이미지로 옮길 때 쓴다.
 */
struct ImageCopy {
    /// @brief 원본 이미지이다.
    Image source;

    /// @brief 원본 image의 현재 layout이다.
    ImageLayout sourceLayout = ImageLayout::TransferSrcOptimal;

    /// @brief 원본 밉 단계이다.
    std::uint32_t sourceMipLevel = 0;

    /// @brief 대상 이미지이다.
    Image destination;

    /// @brief 대상 image의 현재 layout이다.
    ImageLayout destinationLayout = ImageLayout::TransferDstOptimal;

    /// @brief 대상 밉 단계이다.
    std::uint32_t destinationMipLevel = 0;

    /// @brief 복사할 크기이다. 두 이미지에서 같아야 한다.
    Extent2D extent;
};

/**
 * @brief attachment를 clear할 때 채우는 색이다.
 *
 * 성분 범위는 [0, 1]이다. Vulkan의 VkClearColorValue와 같은 float 표기다.
 */
struct ClearColor {
    /// @brief 빨강 성분.
    float red = 0.0f;

    /// @brief 초록 성분.
    float green = 0.0f;

    /// @brief 파랑 성분.
    float blue = 0.0f;

    /// @brief 불투명도. 1이면 불투명하다.
    float alpha = 1.0f;
};

/// @brief render pass가 시작할 때 부착물을 어떻게 처리할지이다.
enum class AttachmentLoadOp : std::uint8_t {
    /// @brief clear 값으로 지운다. 이전 내용은 버린다.
    Clear,
    /// @brief 이전 패스가 남긴 내용을 유지한다.
    Load,
    /// @brief 시작할 때 읽지 않는다. 이전 내용은 버린다.
    DontCare,
};

/**
 * @brief render pass 하나를 기록하는 데 필요한 정보다.
 *
 * colorFormat이 Undefined면 색 부착물이 없는 depth-only render pass이다.
 * 이 경우 color는 무효 핸들이어야 하고 depth는 유효해야 한다.
 */
struct RenderPassDesc {
    /// @brief 색 부착물로 쓸 대상이다. 보통 swapchain.imageView(imageIndex)다.
    ImageView color;

    /**
     * @brief 색 부착물의 픽셀 형식이다.
     *
     * render pass를 만들려면 형식이 필요하다. view 핸들만으로는 형식을 조회할 수
     * 없어 호출자가 넘긴다 — swapchain.format()이 그 값이다.
     */
    Format colorFormat = Format::Undefined;

    /**
     * @brief renderArea이자 framebuffer의 크기다.
     *
     * 대상 이미지의 실제 크기와 같아야 한다. view 핸들만으로는 크기를 조회할 수
     * 없어 호출자가 넘긴다 — swapchain.extent()가 그 값이다.
     */
    Extent2D extent;

    /// @brief 색 부착물을 지울 때 채울 색.
    ClearColor clearColor{};

    /**
     * @brief 깊이 부착물로 쓸 대상이다.
     *
     * swapchain이 주지 않으므로 프레임 루프가 만든 깊이 이미지의 view를 넘긴다.
     * 색 부착물과 크기가 같아야 한다.
     */
    ImageView depth;

    /// @brief 깊이 부착물의 형식이다. 깊이 이미지를 만들 때 쓴 형식과 같아야 한다.
    Format depthFormat = Format::Undefined;

    /// @brief 깊이 부착물을 지울 때 채울 값이다. 1.0이 가장 먼 값이다.
    float clearDepth = 1.0f;

    /// @brief 색 부착물의 load op이다. 기본값 Clear는 기존 단일 패스 경로다.
    AttachmentLoadOp colorLoadOp = AttachmentLoadOp::Clear;

    /// @brief 깊이 부착물의 load op이다. 기본값 Clear는 기존 단일 패스 경로다.
    AttachmentLoadOp depthLoadOp = AttachmentLoadOp::Clear;

    /// @brief 종료 시 깊이 내용을 남길지 여부이다. 뒤 패스가 깊이를 읽을 때만 켠다.
    bool storeDepth = false;

    /**
     * @brief 색 부착물의 render pass 종료 layout이다.
     *
     * 기본값 PresentSrc는 이 pass의 결과를 바로 제시하는 경로(단일 패스)를 뜻한다.
     * 4-A4의 offscreen 패스처럼 결과를 다른 패스가 transfer로 읽어야 하면
     * ColorAttachmentOptimal을 넘겨 그래프가 선언한 마지막 usage와 layout을 맞춘다.
     */
    ImageLayout colorFinalLayout = ImageLayout::PresentSrc;

    /**
     * @brief 깊이 부착물의 render pass 종료 layout이다.
     *
     * 기본값은 깊이 부착물을 계속 깊이 버퍼로 쓰는 경로이다.
     */
    ImageLayout depthFinalLayout = ImageLayout::DepthStencilAttachmentOptimal;
};

/**
 * @brief 기록할 command buffer를 그래픽스 pool에서 만든다.
 *
 * Vulkan은 command buffer를 pool에서 꺼낸다. 이 함수는 버퍼 하나를 꺼내기만 하고,
 * destroyCommandBuffer()는 그 버퍼를 pool로 돌려준다.
 *
 * @param[in] device command buffer를 만들 디바이스.
 * @return 만들어진 command buffer. 프레임 레인 수만큼 만든다.
 */
[[nodiscard]]
CommandBuffer createCommandBuffer(const Device& device);

/**
 * @brief 지정한 역할의 command pool에서 command buffer를 만든다 (5-C2).
 *
 * 업로드·compute 큐에 제출할 command buffer는 그 큐 family의 pool에서 꺼내야
 * 검증 규칙을 지킨다. 전용 family가 없는 역할은 백엔드가 그래픽스 pool로 폴백한다.
 */
[[nodiscard]]
CommandBuffer createCommandBuffer(const Device& device, QueueRole queueRole);

/**
 * @brief command buffer를 그래픽스 pool로 돌려준다.
 */
void destroyCommandBuffer(const Device& device, const CommandBuffer& commandBuffer);

/**
 * @brief 지정한 역할의 pool로 command buffer를 돌려준다 (5-C2).
 */
void destroyCommandBuffer(const Device& device, const CommandBuffer& commandBuffer, QueueRole queueRole);

/**
 * @brief 기록을 시작한다.
 *
 * 이전 기록은 버리고 처음부터 다시 쓴다 — 매 프레임 같은 command buffer를
 * 재사용하기 때문이다 (frame.md §5).
 *
 * @note 그 레인의 이전 제출이 GPU에서 아직 실행 중이면 안 된다. 기록 전에 그 레인의
 *       fence를 기다려야 한다 — 그 순서가 백프레시다 (frame.md §8).
 *
 * @param[in] device        command buffer를 만든 디바이스.
 * @param[in] commandBuffer 기록할 command buffer.
 */
void beginCommandBuffer(const Device& device, const CommandBuffer& commandBuffer);

/**
 * @brief 기록을 닫는다. 닫은 뒤에만 submit()할 수 있다.
 *
 * @param[in] device        command buffer를 만든 디바이스.
 * @param[in] commandBuffer 기록을 닫을 command buffer.
 */
void endCommandBuffer(const Device& device, const CommandBuffer& commandBuffer);

/**
 * @brief 기록 중인 command buffer에 그릴 내용을 넣는 창구이다.
 *
 * renderer는 Device도 CommandBuffer도 받지 않고 이 객체만 받는다
 * (frame.md §2 renderer.record(encoder, target)). 그래서 "renderer는 GPU 상태를
 * 직접 다루지 않는다"는 경계가 관례가 아니라 타입으로 강제된다 (frame.md §3).
 *
 * beginCommandBuffer()와 endCommandBuffer() 사이에서만 유효하다.
 *
 * render pass는 형식만으로 정해지므로 encoder가 들고 있다가 재사용하고, framebuffer는
 * view에 묶이므로 pass마다 만들되 파괴는 다음 pass로 미룬다. 그 상태와 해제 순서 때문에
 * Swapchain과 같이 추상 클래스가 되었다 (phase0.md "RHI 타입은 두 패턴").
 *
 * @note 파괴 시점: framebuffer와 render pass는 recording 중인 command buffer가 참조하는
 *       동안 파괴할 수 없다. 그래서 endRenderPass()가 아니라 다음 beginRenderPass()와
 *       encoder 소멸자에서 파괴한다. 소멸자는 그 레인의 fence 신호와 device.waitIdle()
 *       뒤에만 불려야 한다 — 호출자(프레임 루프)의 계약이다.
 * @note compute 경계: render pass 밖에서 compute pipeline·descriptor·push constant·
 *       dispatch를 같은 command buffer에 기록한다. compute 전용 command buffer 제출,
 *       대기, 비동기 compute queue와의 semaphore 동기화는 이 encoder가 아니라 상위
 *       경로가 소유한다.
 * @note 소유권: CommandEncoder::create()가 만들고, 프레임 루프가 레인마다 하나씩
 *       소유한다. 프레임마다 만들고 버리지 않는다 — 버리는 순간 위의 파괴 시점 규칙을
 *       어기게 된다.
 * @note Thread safety: thread-safe하지 않다. command buffer와 같은 스레드에서 쓴다.
 */
class CommandEncoder {
public:
    /**
     * @brief 기록 중인 command buffer에 붙는 encoder를 만든다.
     *
     * @param[in] device        command buffer를 만든 디바이스.
     * @param[in] commandBuffer beginCommandBuffer()로 열어 둔 command buffer.
     * @return 만들어진 encoder.
     */
    [[nodiscard]]
    static std::unique_ptr<CommandEncoder> create(const Device& device, const CommandBuffer& commandBuffer);

    virtual ~CommandEncoder() = default;

    CommandEncoder(const CommandEncoder&) = delete;
    CommandEncoder& operator=(const CommandEncoder&) = delete;

    /// @brief render pass를 시작한다. 이후 기록은 이 pass에 들어간다.
    virtual void beginRenderPass(const RenderPassDesc& desc) = 0;

    /// @brief render pass를 끝낸다. Phase 0에서 command buffer 하나에 pass가 하나다.
    virtual void endRenderPass() = 0;

    /**
     * @brief 이후 draw에 쓸 파이프라인을 묶는다.
     *
     * render pass가 시작된 뒤에만 부를 수 있다. 파이프라인은 그 render pass와
     * 호환되어야 하며, 호환성은 구조로만 판정되므로 createGraphicsPipeline()이
     * 만든 값을 그대로 넘기면 된다 (pipeline.hpp).
     *
     * @param[in] pipeline 묶을 파이프라인. 유효해야 한다.
     */
    virtual void setPipeline(const GraphicsPipeline& pipeline) = 0;

    /**
     * @brief 묶인 파이프라인의 descriptor set을 바인딩한다.
     *
     * setPipeline() 또는 setComputePipeline() 뒤에만 부를 수 있다. set의 layout은
     * 그 파이프라인의 descriptorSetLayouts 중 해당 set 번호와 호환되어야 한다.
     * graphics pipeline은 render pass 안에서, compute pipeline은 render pass 밖에서
     * 부른다.
     *
     * @param[in] set      바인딩할 set. 이미 기록되어 있어야 한다.
     * @param[in] firstSet 이 set이 놓이는 첫 set 번호. 2-B3은 항상 0이다.
     */
    virtual void bindDescriptorSet(const DescriptorSet& set, std::uint32_t firstSet = 0) = 0;

    /**
     * @brief viewport를 render area 전체로 정한다.
     *
     * viewport는 동적 상태다. 파이프라인에 크기를 박지 않았으므로 draw 전에 매번
     * 넣어야 한다. 그 대신 창 크기가 바뀌어도 파이프라인을 다시 만들지 않아도 된다
     * (frame.md §6).
     *
     * @param[in] extent render area의 크기. render pass의 extent와 같아야 한다.
     */
    virtual void setViewport(const Extent2D& extent) = 0;

    /**
     * @brief scissor 사각형을 render area 전체로 정한다.
     *
     * viewport와 같은 이유로 동적 상태다. scissor 밖의 조각은 버려진다.
     *
     * @param[in] extent render area의 크기. render pass의 extent와 같아야 한다.
     */
    virtual void setScissor(const Extent2D& extent) = 0;

    /**
     * @brief scissor 사각형을 render area 일부로 정한다.
     *
     * UI draw 명령의 clip rect를 반영하는 데 쓴다.
     */
    virtual void setScissorRect(const ScissorRect& rect) = 0;

    /**
     * @brief 정점 버퍼를 묶는다.
     *
     * @note 인덱스 버퍼는 아직 없다. Phase 0은 draw()로 정점만 그린다.
     *
     * @param[in] binding 정점 배치의 binding 번호. VertexLayout::binding과 같아야 한다.
     * @param[in] buffer  묶을 버퍼. BufferUsage::Vertex로 만들어야 한다.
     */
    virtual void setVertexBuffer(std::uint32_t binding, const Buffer& buffer) = 0;

    /**
     * @brief buffer 사이를 복사한다.
     *
     * render pass 밖에서만 기록한다. 업로드 경로는 host-visible staging에서
     * device-local 정점·인덱스 버퍼로 이 명령을 쓴다.
     *
     * @note 복사 뒤 그 버퍼를 셰이더가 읽으려면 bufferBarrier()로 전송 쓰기와
     *       정점·인덱스 읽기 사이의 메모리 의존성을 만들어야 한다.
     *
     * @param[in] source      원본 buffer. BufferUsage::TransferSrc여야 한다.
     * @param[in] destination 대상 buffer. BufferUsage::TransferDst여야 한다.
     * @param[in] region      복사 구간.
     */
    virtual void copyBuffer(const Buffer& source, const Buffer& destination, const BufferCopy& region) = 0;

    /**
     * @brief buffer 하나에 실행·메모리 의존성을 만든다.
     *
     * render pass 밖에서만 기록한다. 2-A4는 staging → GPU 복사 뒤 정점·인덱스
     * 읽기 전에 이 명령을 쓴다. 같은 큐에 나중에 제출되는 draw에도 효력이 있다.
     *
     * @param[in] buffer  대상 buffer.
     * @param[in] barrier 단계·접근 전이 구간.
     */
    virtual void bufferBarrier(const Buffer& buffer, const BufferBarrier& barrier) = 0;

    /**
     * @brief buffer의 픽셀을 image의 한 밉으로 복사한다.
     *
     * render pass 밖에서만 기록한다. 대상 image는 미리
     * ImageLayout::TransferDstOptimal로 전이해야 한다.
     *
     * @param[in] source      원본 buffer. BufferUsage::TransferSrc여야 한다.
     * @param[in] destination 대상 image. ImageUsage::TransferDst여야 한다.
     * @param[in] region      복사 구간.
     */
    virtual void copyBufferToImage(const Buffer& source, const Image& destination, const BufferImageCopy& region) = 0;

    /**
     * @brief image의 한 밉을 buffer로 복사한다 (3-D0-2 캡처).
     *
     * render pass 밖에서만 기록한다. 원본 image는 미리
     * ImageLayout::TransferSrcOptimal로 전이해야 한다.
     *
     * @param[in] source         원본 image. ImageUsage::TransferSrc여야 한다.
     * @param[in] region         복사 구간.
     * @param[in] destination    대상 buffer. BufferUsage::TransferDst여야 한다.
     */
    virtual void copyImageToBuffer(const Image& source, const BufferImageCopy& region, const Buffer& destination) = 0;

    /**
     * @brief image의 한 밉 범위에 실행·메모리 의존성을 만든다.
     *
     * render pass 밖에서만 기록한다. 업로드 복사, 밉 blit, 셰이더 읽기 사이의
     * layout 전이를 이 명령으로 기록한다.
     *
     * @param[in] image   대상 image.
     * @param[in] barrier 전이 범위와 단계·접근.
     */
    virtual void imageBarrier(const Image& image, const ImageBarrier& barrier) = 0;

    /**
     * @brief 한 밉을 다음 밉으로 선형 필터 blit한다.
     *
     * render pass 밖에서만 기록한다. 원본과 대상은 미리 각각
     * TransferSrcOptimal · TransferDstOptimal로 전이해야 한다.
     *
     * @param[in] blit 원본·대상 image, 밉, 크기.
     */
    virtual void blitImage(const ImageBlit& blit) = 0;

    /**
     * @brief image의 한 밉을 필터 없이 같은 크기로 복사한다.
     *
     * render pass 밖에서만 기록한다. 원본과 대상은 미리 각각
     * TransferSrcOptimal · TransferDstOptimal로 전이해야 한다.
     *
     * @param[in] copy 원본·대상 image, 밉, 크기.
     */
    virtual void copyImage(const ImageCopy& copy) = 0;

    /**
     * @brief 인덱스 버퍼를 묶는다.
     *
     * @param[in] buffer 인덱스 버퍼. BufferUsage::Index로 만들어야 한다.
     * @param[in] offset 버퍼 안에서 첫 인덱스의 바이트 오프셋.
     * @param[in] type   인덱스 원소 형식.
     *
     * @note Vulkan은 인덱스 버퍼를 한 번에 하나만 묶으므로 binding 번호가 없다.
     */
    virtual void setIndexBuffer(const Buffer& buffer, std::uint64_t offset, IndexType type) = 0;

    /**
     * @brief 묶인 파이프라인의 push constant를 갱신한다.
     *
     * draw 직전에 오브젝트별 변환·색을 넘기는 용도다. 값은 command buffer에
     * 기록되므로 다음 draw 전에 다시 쓰지 않으면 이전 값이 유지된다.
     *
     * @param[in] stage  push constant를 읽는 셰이더 단계. 파이프라인 layout의
     *                   범위에 포함된 단계여야 한다.
     * @param[in] data   기록할 바이트 배열. 파이프라인 layout 범위 안에 들어가야 한다.
     * @param[in] offset 범위 안에서의 시작 바이트 오프셋.
     *
     * @note setPipeline() 또는 setComputePipeline() 뒤에만 부를 수 있다.
     */
    virtual void pushConstants(ShaderStage stage, std::span<const std::byte> data, std::uint32_t offset = 0) = 0;

    /**
     * @brief query pool의 query들을 되돌린다.
     *
     * 같은 pool에 timestamp를 다시 찍으려면 먼저 되돌려야 한다. render pass 밖에서
     * 부른다 — 이 프레임의 그리기 명령보다 앞선다.
     *
     * @param[in] pool       되돌릴 pool.
     * @param[in] firstQuery 첫 query 인덱스.
     * @param[in] queryCount 되돌릴 query 수. 0이면 안 된다.
     */
    virtual void resetQueryPool(const QueryPool& pool, std::uint32_t firstQuery, std::uint32_t queryCount) = 0;

    /**
     * @brief 이 시점의 GPU timestamp를 기록한다.
     *
     * 기록만 하고 값은 꺼내지 않는다. 값은 그 command buffer의 fence가 신호된 뒤에
     * readElapsedNs()로 읽는다 (phase1.md §5.1). draw마다 부르지 않는다 — 프레임
     * 경계에만 찍는다.
     *
     * @param[in] pool  timestamp를 받을 pool.
     * @param[in] query pool 안의 query 인덱스.
     */
    virtual void writeTimestamp(const QueryPool& pool, std::uint32_t query) = 0;

    /**
     * @brief 묶인 파이프라인과 정점 버퍼로 정점을 그린다.
     *
     * @param[in] vertexCount   그릴 정점 수.
     * @param[in] instanceCount 인스턴스 수. Phase 0은 항상 1이다.
     * @param[in] firstVertex   버퍼에서 첫 정점의 인덱스.
     * @param[in] firstInstance 첫 인스턴스의 번호. Phase 0은 항상 0이다.
     */
    virtual void draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t firstVertex,
                      std::uint32_t firstInstance) = 0;

    /**
     * @brief 인덱스 버퍼로 정점을 그린다.
     *
     * @param[in] indexCount   그릴 인덱스 수.
     * @param[in] instanceCount 인스턴스 수. Phase 2는 항상 1이다.
     * @param[in] firstIndex   인덱스 버퍼 안의 첫 인덱스.
     * @param[in] vertexOffset 정점 인덱스에 더할 값. 보통 0이다.
     * @param[in] firstInstance 첫 인스턴스 번호. 보통 0이다.
     */
    virtual void drawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount, std::uint32_t firstIndex,
                             std::int32_t vertexOffset, std::uint32_t firstInstance) = 0;

    /**
     * @brief 여러 비인덱스 draw를 한 번에 기록한다 (5-A3).
     *
     * 기본 구현은 명령마다 push constant를 갱신하고 draw를 기록한다.
     * 백엔드가 더 나은 묶음을 지원하면 override할 수 있다.
     */
    virtual void drawMulti(std::span<const DrawCommand> commands) {
        for (const DrawCommand& command : commands) {
            if (!command.pushConstants.data.empty()) {
                pushConstants(command.pushConstants.stage, command.pushConstants.data);
            }
            draw(command.vertexCount, command.instanceCount, command.firstVertex, command.firstInstance);
        }
    }

    /**
     * @brief 여러 인덱스 draw를 한 번에 기록한다.
     */
    virtual void drawMultiIndexed(std::span<const DrawIndexedCommand> commands) {
        for (const DrawIndexedCommand& command : commands) {
            if (!command.pushConstants.data.empty()) {
                pushConstants(command.pushConstants.stage, command.pushConstants.data);
            }
            drawIndexed(command.indexCount, command.instanceCount, command.firstIndex, command.vertexOffset,
                        command.firstInstance);
        }
    }

    /**
     * @brief 간접 버퍼에서 draw 인수 하나를 읽어 비인덱스 draw를 기록한다 (5-B2).
     *
     * @param[in] buffer    BufferUsage::Indirect로 만든 버퍼.
     * @param[in] offset    버퍼 안의 시작 바이트. 4바이트 배수여야 한다.
     * @param[in] drawCount 읽을 draw 인수 수. 1 이상이어야 한다.
     * @param[in] stride    인수 하나의 바이트 크기. 4바이트 배수여야 한다.
     */
    virtual void drawIndirect(const Buffer& buffer, std::uint64_t offset, std::uint32_t drawCount,
                              std::uint32_t stride) = 0;

    /**
     * @brief 간접 버퍼에서 draw 인수 하나를 읽어 인덱스 draw를 기록한다.
     */
    virtual void drawIndexedIndirect(const Buffer& buffer, std::uint64_t offset, std::uint32_t drawCount,
                                     std::uint32_t stride) = 0;

    /// @brief GPU count buffer를 사용하는 비인덱스 간접 draw (5-C4).
    virtual void drawIndirectCount(const Buffer& buffer, std::uint64_t offset, const Buffer& countBuffer,
                                   std::uint64_t countOffset, std::uint32_t maxDrawCount, std::uint32_t stride) = 0;

    /// @brief GPU count buffer를 사용하는 인덱스 간접 draw (5-C4).
    virtual void drawIndexedIndirectCount(const Buffer& buffer, std::uint64_t offset, const Buffer& countBuffer,
                                          std::uint64_t countOffset, std::uint32_t maxDrawCount,
                                          std::uint32_t stride) = 0;

    /**
     * @brief compute pipeline을 묶는다.
     *
     * render pass 밖에서만 부른다. 이후 bindDescriptorSet()과 pushConstants()는
     * 묶인 compute pipeline의 layout으로 해석한다. compute 명령도 command buffer에
     * 기록하는 명령이므로 이 encoder가 직접 소유한다. compute 전용 command buffer
     * 제출과 비동기 compute queue·semaphore 동기화는 상위 경로가 소유한다.
     *
     * @param[in] pipeline 묶을 compute pipeline. 유효해야 한다.
     */
    virtual void setComputePipeline(const ComputePipeline& pipeline) = 0;

    /**
     * @brief compute pipeline로 workgroup dispatch를 기록한다.
     *
     * setComputePipeline() 뒤 render pass 밖에서만 부른다.
     *
     * @param[in] groupCountX X 방향 workgroup 수. 1 이상이어야 한다.
     * @param[in] groupCountY Y 방향 workgroup 수. 1 이상이어야 한다.
     * @param[in] groupCountZ Z 방향 workgroup 수. 1 이상이어야 한다.
     */
    virtual void dispatch(std::uint32_t groupCountX, std::uint32_t groupCountY, std::uint32_t groupCountZ) = 0;

protected:
    /**
     * @brief backend 파생 클래스만 만들 수 있다.
     *
     * 복사 생성자를 지웠으므로 기본 생성자도 함께 사라진다. 파생 클래스가 기반을
     * 만들 수 있도록 여기서 되살린다.
     */
    CommandEncoder() = default;
};

/**
 * @brief submit()이 기다리고 신호할 동기화 객체들과 제출 대상 큐이다.
 *
 * 두 semaphore의 색인 체계가 다르다. waitSemaphore는 프레임 인덱스로,
 * signalSemaphore는 swapchain 이미지 인덱스로 고른다 (frame.md §5). 지정 초기화로
 * 넘기면 어느 배열에서 꺼낸 값인지 호출부에 드러나 실수를 줄인다.
 */
struct SubmitDesc {
    /// @brief acquire가 신호하는 semaphore. 이 제출은 그것을 기다린다.
    Semaphore waitSemaphore;

    /// @brief 제출이 끝나면 신호할 semaphore. present가 그것을 기다린다.
    Semaphore signalSemaphore;

    /// @brief 제출이 끝나면 신호할 fence. CPU는 다음 프레임에 이 fence를 기다린다.
    Fence fence;

    /// @brief 업로드 큐 제출이 신호하는 semaphore이다.
    Semaphore uploadWaitSemaphore{};

    /// @brief compute 제출이 신호하는 semaphore (5-C3). 그래픽스 제출이 기다린다.
    Semaphore computeWaitSemaphore{};

    /// @brief 이 제출을 받을 큐 역할이다. 기본값은 그래픽스 큐이다.
    QueueRole queueRole = QueueRole::Graphics;
};

/**
 * @brief 기록한 command buffer를 큐에 올린다.
 *
 * 제출은 waitSemaphore를 기다렸다가 시작하고, 끝나면 signalSemaphore와 fence를
 * 신호한다. fence가 백프레셔의 근거다 — 다음 프레임이 이 fence를 기다리면 GPU보다
 * 앞서가지 못하고, 지연 파괴도 이 신호를 "더는 쓰지 않는다"의 증거로 쓴다
 * (frame.md §5, §9).
 *
 * @param[in] device        command buffer를 만든 디바이스.
 * @param[in] commandBuffer 기록을 닫은 command buffer.
 * @param[in] desc          기다릴 semaphore, 신호할 semaphore, fence와 제출 대상 큐 역할.
 *
 * @note 레이아웃 전이는 호출자가 하지 않는다. render pass가 initialLayout과
 *       finalLayout으로 처리하므로 제출 앞뒤에 barrier를 넣을 필요가 없다
 *       (frame.md §8).
 */
void submit(const Device& device, const CommandBuffer& commandBuffer, const SubmitDesc& desc);

/**
 * @brief swapchain과 무관한 command buffer를 그래픽스 큐로 제출하고 fence로 완료를 알린다.
 *
 * 업로드 전용이다. wait/signal semaphore가 없으므로 acquire/present와 얽히지 않는다.
 * fence가 신호된 뒤에 staging을 해제해야 한다.
 *
 * @param[in] device        command buffer를 만든 디바이스.
 * @param[in] commandBuffer 기록을 닫은 command buffer.
 * @param[in] fence         제출 완료를 알릴 fence.
 */
void submit(const Device& device, const CommandBuffer& commandBuffer, const Fence& fence);

/**
 * @brief swapchain과 무관한 command buffer를 지정한 역할의 큐로 제출하고 fence로 완료를 알린다 (5-C1).
 *
 * @param[in] device        command buffer를 만든 디바이스.
 * @param[in] commandBuffer 기록을 닫은 command buffer.
 * @param[in] fence         제출 완료를 알릴 fence.
 * @param[in] queueRole     제출 대상 큐 역할. 전용 큐가 없으면 그래픽스 큐로 폴백한다.
 */
void submit(const Device& device, const CommandBuffer& commandBuffer, const Fence& fence, QueueRole queueRole);

/**
 * @brief swapchain과 무관한 command buffer를 지정한 역할의 큐로 제출하고
 *        완료를 semaphore와 fence로 알린다 (5-C2).
 *
 * 업로드 큐가 사용한다. signalSemaphore가 유효하면 제출 완료 시 신호하고,
 * 그래픽스 제출이 waitSemaphore로 그 완료를 기다린다.
 *
 * @param[in] device          command buffer를 만든 디바이스.
 * @param[in] commandBuffer   기록을 닫은 command buffer.
 * @param[in] fence           제출 완료를 알릴 fence.
 * @param[in] queueRole       제출 대상 큐 역할.
 * @param[in] signalSemaphore 제출 완료를 알릴 선택적 semaphore. 무효면 신호하지 않는다.
 */
void submit(const Device& device, const CommandBuffer& commandBuffer, const Fence& fence, QueueRole queueRole,
            const Semaphore& signalSemaphore);

} // namespace nxt::graphics::rhi
