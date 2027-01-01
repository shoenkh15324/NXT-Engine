#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/frame/frame_context.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <optional>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief 프리셋 하나의 환경 색상표이다 (4-A5).
 *
 * 하늘 세 색은 로드맵이 정한 값이고, 그리드 색과 축 색은 같은 명도 체계로 정한 값이다.
 * 축 색(X 빨강, Z 파랑)은 프리셋과 무관하게 고정한다.
 */
struct EnvironmentColors {
    math::Vec3 zenith{};
    math::Vec3 horizon{};
    math::Vec3 ground{};
    math::Vec3 gridMinor{};
    math::Vec3 gridMajor{};
    math::Vec3 axisX{0.90f, 0.30f, 0.25f};
    math::Vec3 axisZ{0.30f, 0.55f, 0.95f};
};

/// @brief 프리셋 종류에 대응하는 색상표를 반환한다.
[[nodiscard]]
const EnvironmentColors& environmentColorsFor(EnvironmentPreset preset) noexcept;

/**
 * @brief 스카이 셰이더에 넘기는 push constant이다 (sky.frag와 같은 배치, 128바이트).
 */
struct alignas(16) SkyPushConstants {
    math::Mat4 inverseViewProjection{};
    math::Vec4 zenith{};
    math::Vec4 horizon{};
    math::Vec4 ground{};
    math::Vec4 cameraPos{};
};

static_assert(offsetof(SkyPushConstants, zenith) == 64);
static_assert(offsetof(SkyPushConstants, cameraPos) == 112);
static_assert(sizeof(SkyPushConstants) == 128);
inline constexpr std::uint32_t kSkyPushConstantSize = static_cast<std::uint32_t>(sizeof(SkyPushConstants));

/**
 * @brief 그리드 셰이더에 넘기는 uniform block 내용이다 (grid.frag와 같은 배치, 208바이트).
 *
 * inverseViewProjection으로 광선을 만들고 viewProjection으로 깊이를 구한다.
 * minor.w는 offscreen R/B 스왑 플래그, major.w는 칸 크기이고 나머지 w는 0이다.
 */
struct alignas(16) GridPushConstants {
    math::Mat4 inverseViewProjection{};
    math::Mat4 viewProjection{};
    math::Vec4 minor{};
    math::Vec4 major{};
    math::Vec4 axisX{};
    math::Vec4 axisZ{};
    math::Vec4 cameraPosition{};
};

static_assert(offsetof(GridPushConstants, minor) == 128);
static_assert(offsetof(GridPushConstants, major) == 144);
static_assert(offsetof(GridPushConstants, cameraPosition) == 192);
static_assert(sizeof(GridPushConstants) == 208);
inline constexpr std::uint32_t kGridPushConstantSize = static_cast<std::uint32_t>(sizeof(GridPushConstants));

/**
 * @brief 환경 패스 생성 설정이다.
 */
struct EnvironmentPassDesc {
    /// @brief 색 부착물의 형식.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief offscreen 색 부착물의 형식이다. 다르면 그 형식의 파이프라인도 만든다.
    rhi::Format offscreenColorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief 스카이 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyVertexShader;

    /// @brief 스카이 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> skyFragmentShader;

    /// @brief cubemap 스카이 프래그먼트 단계 SPIR-V 워드 배열이다 (5-D1). 비어 있으면 절차적 하늘만 만든다.
    std::span<const std::uint32_t> skyCubemapFragmentShader;

    /// @brief cubemap 스카이 descriptor set 0 layout이다. 외부 소유 핸들이다.
    rhi::DescriptorSetLayout skyCubemapLayout{};

    /// @brief 그리드 버텍스 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridVertexShader;

    /// @brief 그리드 프래그먼트 단계 SPIR-V 워드 배열.
    std::span<const std::uint32_t> gridFragmentShader;
};

/**
 * @brief 절차적 하늘과 셰이더 그리드를 그리는 환경 패스이다 (4-A5).
 *
 * 스카이는 fullscreen triangle을 inverse view-projection으로 되돌려 방향을 구하고,
 * 그리드는 y=0 평면에서 world 좌표로 선을 친다. 두 파이프라인 모두 생성자에서만
 * 만들고 프레임 중에는 만들지 않는다. 정점은 셰이더가 만들므로 정점 버퍼가 없다.
 *
 * @note 수명을 가진 객체다. 디바이스보다 먼저 만들어지고 먼저 파괴되어야 한다.
 * @note Thread safety: thread-safe하지 않다. 렌더 스레드 하나에서만 쓴다.
 */
class EnvironmentPass {
public:
    EnvironmentPass(const rhi::Device& device, const EnvironmentPassDesc& desc);

    ~EnvironmentPass();

    EnvironmentPass(const EnvironmentPass&) = delete;
    EnvironmentPass& operator=(const EnvironmentPass&) = delete;
    EnvironmentPass(EnvironmentPass&&) = delete;
    EnvironmentPass& operator=(EnvironmentPass&&) = delete;

    /// @brief 두 파이프라인을 해제한다. device.waitIdle() 뒤에 부른다.
    void destroy() noexcept;

    /**
     * @brief 스카이 패스를 그래프 노드로 선언한다. 색 부착물을 쓰기로 선언하고,
     *        cubemap 스카이일 때 pre-filtered 환경 큐브맵을 sampled 읽기로 선언한다 (5-D3).
     * @param environmentSampled pre-filtered 큐브맵 참조이다. 없으면 읽기를 선언하지 않는다.
     * @return 선언된 패스 인덱스이다.
     */
    [[nodiscard]]
    std::size_t declareSky(RenderGraph& graph, ResourceRef colorAttachment,
                           std::optional<ResourceRef> environmentSampled, PassCallback callback) const;

    /**
     * @brief 그리드 패스를 그래프 노드로 선언한다. 깊이는 읽기로 선언한다.
     * @return 선언된 패스 인덱스이다.
     */
    [[nodiscard]]
    std::size_t declareGrid(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef depthAttachment,
                            PassCallback callback) const;

    /// @brief 스카이 render pass를 시작해 배경을 그리고 끝낸다.
    ///
    /// context.environment.skybox가 Cubemap이고 skyCubemapSet과 파이프라인이
    /// 유효하면 pre-filtered cubemap을 쓰고, 그렇지 않으면 절차적 하늘로 폴백한다.
    void recordSky(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, const FrameContext& context,
                   const rhi::DescriptorSet& skyCubemapSet) const;

    /// @brief 그리드 render pass를 시작해 기준면을 그리고 끝낸다.
    void recordGrid(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, const FrameContext& context) const;

private:
    [[nodiscard]]
    rhi::GraphicsPipeline makePipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                       rhi::Format colorFormat, const rhi::DepthState& depth, bool blendEnabled,
                                       std::span<const rhi::PushConstantRange> pushRanges,
                                       std::span<const rhi::DescriptorSetLayout> setLayouts) const;

    /// @brief 그리드 uniform 슬롯 수이다. 프레임 레인보다 넉넉히 잡는다.
    static constexpr std::size_t kGridUniformSlots = 16;

    const rhi::Device& device_;
    rhi::Format depthFormat_{rhi::Format::Undefined};
    std::map<rhi::Format, rhi::GraphicsPipeline> skyPipelines_;
    std::map<rhi::Format, rhi::GraphicsPipeline> skyCubemapPipelines_;
    std::map<rhi::Format, rhi::GraphicsPipeline> gridPipelines_;

    /// @brief 그리드 uniform buffer의 descriptor layout이다.
    rhi::DescriptorSetLayout gridUniformLayout_{};

    /// @brief 그리드 uniform descriptor pool이다.
    rhi::DescriptorPool gridUniformPool_{};

    /// @brief 프레임 레인별 uniform buffer이다.
    std::array<rhi::BufferAllocation, kGridUniformSlots> gridUniformBuffers_{};

    /// @brief 프레임 레인별 descriptor set이다.
    std::array<rhi::DescriptorSet, kGridUniformSlots> gridUniformSets_{};

    /// @brief 슬롯별 상시 매핑 주소이다. 생성 때 한 번 매핑하고 소멸 때 푼다.
    std::array<void*, kGridUniformSlots> gridUniformMapped_{};
};

} // namespace nxt::renderer
