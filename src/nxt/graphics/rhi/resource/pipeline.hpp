#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/common/enums.hpp>
#include <nxt/graphics/rhi/common/handle.hpp>
#include <nxt/graphics/rhi/resource/descriptor.hpp>
#include <nxt/graphics/rhi/resource/shader.hpp>
#include <span>

namespace nxt::graphics::rhi {

class Device;

/// @brief GraphicsPipeline을 다른 종류의 리소스와 구분하기 위한 빈 태그이다.
struct GraphicsPipelineTag {};

/// @brief ComputePipeline을 다른 리소스와 구분하기 위한 빈 태그이다.
struct ComputePipelineTag {};

/// @brief 정점 버퍼의 입력 보폭 설정이다.
enum class VertexInputRate : std::uint8_t {
    /// @brief 정점 하나마다 다음 속성으로 이동한다.
    Vertex = 0,

    /// @brief 인스턴스 하나마다 다음 속성으로 이동한다.
    Instance,
};

struct VertexAttribute {
    /// @brief shader가 이 속성을 찾는 번호이다.
    std::uint32_t location = 0;

    /// @brief 정점/인스턴스 시작에서 이 속성까지의 바이트 수이다.
    std::uint32_t offset = 0;

    /// @brief 속성 하나를 이루는 형식이다.
    Format format = Format::R32G32B32Sfloat;

    /// @brief 이 속성이 속한 vertex binding 번호이다.
    std::uint32_t binding = 0;
};

/// @brief vertex buffer binding 하나의 stride와 step rate이다.
struct VertexBufferBinding {
    /// @brief 정점 버퍼를 묶는 번호이다.
    std::uint32_t binding = 0;

    /// @brief 정점 또는 인스턴스 하나의 크기이다.
    std::uint32_t stride = 0;

    /// @brief 이 binding이 정점 단위인지 인스턴스 단위인지 정한다.
    VertexInputRate inputRate = VertexInputRate::Vertex;
};

/**
 * @brief 정점 입력 layout이다.
 *
 * 4-D3부터 binding을 여러 개 둘 수 있다. binding 0은 per-vertex,
 * binding 1은 per-instance 데이터에 사용한다.
 */
struct VertexLayout {
    /// @brief 파이프라인이 사용하는 vertex binding 목록이다.
    std::span<const VertexBufferBinding> bindings;

    /// @brief 파이프라인이 사용하는 vertex attribute 목록이다.
    std::span<const VertexAttribute> attributes;
};

/**
 * @brief 파이프라인이 셰이더에 넘기는 push constant 범위이다.
 *
 * push constant는 draw마다 바뀌는 작은 상수를 command buffer에 직접 넣는 경로다.
 * Phase 1은 오브젝트별 mat4 변환과 vec4 색을 이 경로로 넘긴다.
 *
 * @note size가 0이면 push constant를 쓰지 않는 파이프라인이다.
 * @note offset과 size는 4의 배수여야 한다. Vulkan이 보장하는 최소 크기는 128바이트다.
 */
struct PushConstantRange {
    /// @brief 이 범위를 읽는 셰이더 단계이다.
    ShaderStage stage = ShaderStage::Vertex;

    /// @brief 범위의 시작 바이트 오프셋이다.
    std::uint32_t offset = 0;

    /// @brief 범위의 바이트 크기이다. 0이면 쓰지 않는다.
    std::uint32_t size = 0;
};

/// @brief 삼각형의 앞면을 어느 쪽으로 볼지 정한다.
struct RasterizerState {
    /// @brief 버릴 면이다. 기본값은 뒷면을 버린다.
    CullMode cullMode = CullMode::Back;

    /// @brief 정점이 감기는 방향 중 어느 쪽을 앞면으로 볼지 정한다.
    FrontFace frontFace = FrontFace::CounterClockwise;

    /// @brief slope-scaled depth bias를 켤지 여부이다 (4-C2).
    bool depthBiasEnable = false;

    /// @brief depth bias 상수 배율이다. depthBiasEnable이 false면 쓰이지 않는다.
    float depthBiasConstantFactor = 0.0f;

    /// @brief 깊이 기울기에 곱하는 bias 배율이다. depthBiasEnable이 false면 쓰이지 않는다.
    float depthBiasSlopeFactor = 0.0f;

    /// @brief depth bias의 최대 상한이다. 0이면 상한을 적용하지 않는다.
    float depthBiasClamp = 0.0f;
};

/**
 * @brief 깊이 테스트와 깊이 쓰기를 어떻게 할지 정한다.
 *
 * 깊이 테스트가 켜져 있으면 새 조각의 깊이를 깊이 버퍼의 값과 compareOp로 비교하고,
 * 통과한 조각만 색 부착물에 쓴다. writeEnabled가 켜져 있으면 통과한 조각의 깊이로
 * 버퍼를 갱신한다.
 *
 * @note 기본값은 둘 다 꺼짐이다. 깊이 부착물이 있다는 사실만으로 테스트를 켜지
 *       않는다 — 깊이 없이 그리는 패스도 같은 render pass를 쓸 수 있다.
 */
struct DepthState {
    /// @brief 깊이 테스트를 할지 여부이다.
    bool testEnabled = false;

    /// @brief 통과한 조각의 깊이를 버퍼에 쓸지 여부이다.
    bool writeEnabled = false;

    /// @brief 깊이를 비교하는 방법이다. testEnabled가 false면 쓰이지 않는다.
    CompareOp compareOp = CompareOp::Less;
};

/**
 * @brief graphics pipeline을 만드는 데 필요한 설정이다.
 *
 * Phase 0은 버텍스·프래그먼트 두 단계만 썼고 pipeline layout이 비어 있었다.
 * Phase 1은 오브젝트별 변환·색을 push constant로 넘기므로 그 범위를 함께 받는다.
 *
 * 2-B3부터 descriptor set layout을 받아 pipeline layout에 넣는다. set 번호는
 * descriptorSetLayouts의 순서다.
 *
 * 깊이 부착물은 항상 있다. Phase 0의 render pass가 색 부착물과 깊이 부착물을 함께
 * 쓰기 때문이다 (phase0.md B4). 그래서 depthFormat을 비워 둘 수 없고, 깊이 테스트를
 * 켤지는 DepthState가 정한다.
 */
struct GraphicsPipelineDesc {
    /// @brief 버텍스 단계 셰이더이다. 유효해야 한다.
    Shader vertexShader;

    /// @brief 프래그먼트 단계 셰이더이다. 유효해야 한다.
    Shader fragmentShader;

    /// @brief 정점 버퍼의 배치이다.
    VertexLayout vertexLayout;

    /// @brief 정점을 잇는 방식이다.
    Topology topology = Topology::TriangleList;

    /// @brief 면을 버리는 방식이다.
    RasterizerState rasterizer{};

    /// @brief 색 부착물의 형식이다. depth-only pipeline이면 Undefined이다.
    ///        Swapchain::format()과 같아야 한다.
    Format colorFormat = Format::Undefined;

    /// @brief 깊이 부착물의 형식이다. RenderPassDesc::depthFormat과 같아야 한다.
    Format depthFormat = Format::Undefined;

    /// @brief 깊이 테스트와 깊이 쓰기 상태이다.
    DepthState depth{};

    /// @brief 색 부착물에 알파 블렌딩을 쓸지 여부이다. 그리드 페이드가 쓴다.
    bool blendEnabled = false;

    /**
     * @brief 이 파이프라인이 쓰는 push constant 범위들이다.
     *
     * 빈 span이면 빈 layout을 만든다. 범위마다 읽는 셰이더 단계가 다르므로
     * 정점만 읽는 행렬과 프래그먼트만 읽는 색을 분리해 선언할 수 있다.
     */
    std::span<const PushConstantRange> pushConstants;

    /**
     * @brief 이 파이프라인이 쓰는 descriptor set layout들이다. set 번호 순서다.
     *
     * 빈 span이면 descriptor를 쓰지 않는 파이프라인이다. layout은 호출자가 소유하며
     * 이 파이프라인보다 오래 살아야 한다.
     *
     * @note createGraphicsPipeline()이 반환할 때까지만 유효하면 된다.
     */
    std::span<const DescriptorSetLayout> descriptorSetLayouts;
};

/**
 * @brief compute pipeline을 만드는 데 필요한 설정이다.
 *
 * compute 셰이더 하나와 그 셰이더가 읽는 push constant 범위, descriptor set
 * layout을 받는다. graphics 단계·정점 입력·render pass 호환성은 필요 없다.
 */
struct ComputePipelineDesc {
    /// @brief compute 셰이더이다. 유효해야 한다.
    Shader computeShader;

    /// @brief compute 셰이더가 읽는 push constant 범위이다. size가 0인 범위는 쓰지 않는다.
    std::span<const PushConstantRange> pushConstants;

    /// @brief compute 파이프라인이 쓰는 descriptor set layout들이다. set 번호 순서다.
    std::span<const DescriptorSetLayout> descriptorSetLayouts;
};

/**
 * @brief 정점을 화면에 그리는 데 필요한 상태를 묶은 객체이다.
 *
 * viewport와 scissor는 동적 상태다. 파이프라인에 크기를 박지 않으므로 창 크기가
 * 바뀌어도 다시 만들 필요가 없다. 대신 그리기 전에 encoder가 매 프레임
 * setViewport() · setScissor()로 값을 넣어야 한다 (frame.md §6).
 *
 * @note 값 핸들이다. vk 핸들 외에 자체 상태가 없다 (phase0.md "RHI 타입은 두 패턴").
 * @note 소유권이 없다. createGraphicsPipeline()이 만들고
 *       destroyGraphicsPipeline()이 해제한다.
 */
using GraphicsPipeline = ResourceHandle<GraphicsPipelineTag>;

/// @brief compute dispatch에 쓰는 파이프라인이다. 핸들 외에 자체 상태가 없다.
using ComputePipeline = ResourceHandle<ComputePipelineTag>;

/**
 * @brief graphics pipeline을 만든다.
 *
 * 파이프라인은 render pass와 호환되어야 하는데, 그 render pass는 그릴 때 encoder가
 * 만드는 것과 구조가 같다. 그래서 이 함수는 잠시 호환용 render pass를 만들어
 * 생성 호출에만 쓰고 바로 파괴한다. 파이프라인은 render pass 핸들을 보관하지
 * 않으므로 이후 그리기에 영향이 없다.
 *
 * @param[in] device 파이프라인을 만들 디바이스.
 * @param[in] desc   파이프라인 설정. 셰이더 두 개와 vertexLayout이 유효해야 한다.
 *
 * @return 만들어진 파이프라인.
 */
[[nodiscard]]
GraphicsPipeline createGraphicsPipeline(const Device& device, const GraphicsPipelineDesc& desc);

/**
 * @brief compute pipeline을 만든다.
 *
 * graphics pipeline과 달리 render pass와 호환될 필요가 없으므로 호환용 render pass를
 * 만들지 않는다. pipeline layout은 파이프라인과 함께 등록해 두고 해제할 때 파괴한다.
 *
 * @param[in] device compute pipeline을 만들 디바이스.
 * @param[in] desc   compute 셰이더·push constant 범위·descriptor set layout 설정.
 * @return 만들어진 compute pipeline.
 */
[[nodiscard]]
ComputePipeline createComputePipeline(const Device& device, const ComputePipelineDesc& desc);

/**
 * @brief graphics pipeline을 해제한다.
 *
 * recording 중인 command buffer가 이 파이프라인을 참조하고 있으면 안 된다.
 * 프레임 경계에서 호출한다 (rhi.md §9).
 *
 * @param[in] device   파이프라인을 만든 디바이스.
 * @param[in] pipeline 해제할 파이프라인.
 */
void destroyGraphicsPipeline(const Device& device, const GraphicsPipeline& pipeline);

/**
 * @brief compute pipeline을 해제한다.
 *
 * recording 중인 command buffer가 이 파이프라인을 참조하고 있으면 안 된다.
 * 파이프라인과 함께 등록해 둔 pipeline layout도 함께 파괴한다.
 *
 * @param[in] device   compute pipeline을 만든 디바이스.
 * @param[in] pipeline 해제할 compute pipeline.
 */
void destroyComputePipeline(const Device& device, const ComputePipeline& pipeline);

} // namespace nxt::graphics::rhi
