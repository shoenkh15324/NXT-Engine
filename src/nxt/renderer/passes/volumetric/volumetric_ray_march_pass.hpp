#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <nxt/graphics/rhi/rhi.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec4.hpp>
#include <nxt/renderer/graph/render_graph.hpp>
#include <nxt/renderer/passes/volumetric/volume_transfer_function.hpp>
#include <nxt/renderer/texture/volume_texture.hpp>
#include <span>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/// @brief 레이 마칭 패스의 descriptor set 번호이다 (6-B2).
inline constexpr std::uint32_t kVolumetricRayMarchSet = 0u;

/// @brief 레이 마칭 fragment 셰이더가 읽는 sampler3D binding 번호이다 (6-B2).
inline constexpr std::uint32_t kVolumeRayMarchTextureBinding = 0u;

/// @brief 레이 마칭 fragment 셰이더가 읽는 전송 함수 LUT sampler2D binding 번호이다 (6-B3).
inline constexpr std::uint32_t kVolumeRayMarchTransferBinding = 1u;

/// @brief 기본 레이 마칭 스텝 수이다 (6-B2). 품질·성능 기준점이다.
inline constexpr std::uint32_t kDefaultRayMarchSteps = 64u;

/// @brief 레이 마칭 스텝 수 하한이다. CLI 검증과 함께 쓴다.
inline constexpr std::uint32_t kMinRayMarchSteps = 8u;

/// @brief 레이 마칭 스텝 수 상한이다. 무거운 값을 실수로 넣는 것을 막는다.
inline constexpr std::uint32_t kMaxRayMarchSteps = 512u;

/// @brief 볼륨 텍스처가 차지하는 월드 박스 최소 좌표이다. initialVolumeTexel의 [-1,1]³ 대응이다.
inline constexpr float kVolumeWorldMin = -1.0f;

/// @brief 볼륨 텍스처가 차지하는 월드 박스 최대 좌표이다.
inline constexpr float kVolumeWorldMax = 1.0f;

/// @brief LUT 색인 앞 밀도에 곱하는 정규화 배율이다 (6-B3). 1.0이면 밀도 [0,1]을 그대로 색인한다.
inline constexpr float kVolumeTransferDensityScale = 1.0f;

/// @brief LUT 알파에 곱하는 불투명도 배율이다 (6-B2·6-B3). 알파 기울기 파라미터이다.
inline constexpr float kVolumeTransferOpacityScale = 12.0f;

/// @brief 볼륨 레이 마칭 패스 생성 설정이다.
struct VolumetricRayMarchPassDesc {
    /// @brief 레이 마칭을 켤지 여부이다. 셰이더·볼륨이 준비되지 않으면 패스가 스스로 꺼진다.
    bool enabled{false};

    /// @brief 직접 출력 색 부착물의 형식이다.
    rhi::Format colorFormat{rhi::Format::Undefined};

    /// @brief offscreen/후처리 중간 색 부착물의 형식이다.
    rhi::Format offscreenColorFormat{rhi::Format::Undefined};

    /// @brief 깊이 부착물의 형식이다.
    rhi::Format depthFormat{rhi::Format::Undefined};

    /// @brief fullscreen triangle vertex SPIR-V 워드 배열이다. postprocess.vert를 재사용한다.
    std::span<const std::uint32_t> vertexShader;

    /// @brief 레이 마칭 fragment SPIR-V 워드 배열이다.
    std::span<const std::uint32_t> fragmentShader;

    /// @brief 픽셀당 보행 스텝 수이다. [1, kMaxRayMarchSteps]로 자른다.
    std::uint32_t rayMarchSteps{kDefaultRayMarchSteps};
};

/**
 * @brief 정적 볼륨 텍스처를 픽셀 광선 보행으로 시각화한다 (6-B2, 6-B3, 6-C3).
 *
 * fullscreen triangle 한 번의 draw로 화면 전체를 덮고, 프래그먼트 셰이더가
 * 근평면·원평면 역투영으로 픽셀 광선을 만들어 월드 박스와 슬랩 교차한 뒤
 * 앞→뒤 알파 합성으로 색을 누적한다. 볼륨 뷰·샘플러와 전송 함수 LUT는 각각
 * VolumeTexture·VolumeTransferFunction이 소유한 것을 생성 때 한 번 descriptor
 * set에 묶는다. 6-C3부터 GPU LUT는 현재 활성 tf 모델 한 행을 담고, 모델
 * 변경은 Engine이 프레임 예산 안에서 LUT를 다시 올려 교체한다.
 * FrameContext.volumeTransferTexelColor는 texel 프리셋의 GBA 색 모드를 고른다.
 * 출력은 표준 알파 블렌드로 씬 색 위에 합성된다.
 */
class VolumetricRayMarchPass final {
public:
    VolumetricRayMarchPass(const rhi::Device& device, const VolumetricRayMarchPassDesc& desc,
                           const VolumeTexture& volume, const VolumeTransferFunction& transfer);
    ~VolumetricRayMarchPass();

    VolumetricRayMarchPass(const VolumetricRayMarchPass&) = delete;
    VolumetricRayMarchPass& operator=(const VolumetricRayMarchPass&) = delete;
    VolumetricRayMarchPass(VolumetricRayMarchPass&&) = delete;
    VolumetricRayMarchPass& operator=(VolumetricRayMarchPass&&) = delete;

    /// @brief 패스가 완전히 생성되었는지 반환한다.
    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 클램프된 실제 보행 스텝 수이다.
    [[nodiscard]]
    std::uint32_t rayMarchSteps() const noexcept {
        return rayMarchSteps_;
    }

    /// @brief 다음 프레임부터 쓸 보행 스텝 수를 갱신한다 (6-C5 Live 파라미터).
    ///
    /// 파이프라인·descriptor를 다시 만들지 않고 push constant만 바꾼다.
    void setRayMarchSteps(std::uint32_t steps) noexcept;

    /**
     * @brief 볼륨 descriptor binding을 새 이미지 뷰·샘플러로 다시 묶는다 (6-C2).
     *
     * 데이터셋 교체가 활성 볼륨 이미지를 바꾼 뒤에 부른다. 이전 view를 참조하는
     * 제출이 남아 있으면 안 되므로 GPU가 유휴 상태일 때만 호출한다.
     */
    void rebindVolume(rhi::ImageView view, rhi::Sampler sampler) noexcept;

    /// @brief RenderGraph에 레이 마칭 패스를 선언한다.
    [[nodiscard]]
    std::size_t declare(RenderGraph& graph, ResourceRef colorAttachment, ResourceRef volumeTexture,
                        PassCallback callback) const;

    /// @brief 이번 프레임 카메라로 볼륨을 보행하는 render pass를 기록한다.
    void record(rhi::CommandEncoder& encoder, const rhi::RenderPassDesc& target, const FrameContext& context) const;

    /// @brief pipeline·descriptor를 해제한다. device.waitIdle() 뒤에 호출한다.
    void destroy() noexcept;

private:
    /**
     * @brief 레이 마칭 셰이더에 넘기는 push constant이다 (volume_ray_march.frag와 같은 배치, 128바이트).
     *
     * volumeMin.w는 LUT 색인 앞 밀도 배율, volumeMax.w는 LUT 알파 뒤 불투명도
     * 배율, march는 x=화면 폭, y=화면 높이, z=스텝 수, w=0(예약), transfer는
     * x=LUT 행(0: 단일 행), y=텍셀 색 모드(1=볼륨 텍스처 GBA, 0=LUT 색),
     * z=LUT 행 수(1)이다.
     */
    struct alignas(16) RayMarchPushConstants {
        math::Mat4 inverseViewProjection{};
        math::Vec4 volumeMin{};
        math::Vec4 volumeMax{};
        math::Vec4 march{};
        math::Vec4 transfer{};
    };

    static_assert(offsetof(RayMarchPushConstants, volumeMin) == 64);
    static_assert(offsetof(RayMarchPushConstants, volumeMax) == 80);
    static_assert(offsetof(RayMarchPushConstants, march) == 96);
    static_assert(offsetof(RayMarchPushConstants, transfer) == 112);
    static_assert(sizeof(RayMarchPushConstants) == 128);

    [[nodiscard]]
    rhi::GraphicsPipeline makePipeline(const rhi::Shader& vertexShader, const rhi::Shader& fragmentShader,
                                       rhi::Format colorFormat) const;

    const rhi::Device& device_;
    rhi::Format depthFormat_{rhi::Format::Undefined};
    bool enabled_{false};
    bool destroyed_{false};
    std::uint32_t rayMarchSteps_{kDefaultRayMarchSteps};

    std::map<rhi::Format, rhi::GraphicsPipeline> pipelines_;
    rhi::DescriptorSetLayout setLayout_{};
    rhi::DescriptorPool pool_{};
    rhi::DescriptorSet volumeSet_{};
};

} // namespace nxt::renderer
