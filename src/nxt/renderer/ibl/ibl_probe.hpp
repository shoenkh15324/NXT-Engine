#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>
#include <span>
#include <vector>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/* @brief pre-filtered cubemap의 밉 단계 수에서 셰이더가 쓸 최대 LOD를 계산한다.
 *
 * textureLod의 LOD 범위는 0부터 (mipLevels - 1)까지다. 밉이 1개 이하면 LOD 0만
 * 존재하므로 0을 돌려준다. 0밉 입력은 1밉 zero cubemap과 같게 0으로 클램프한다.
 */
[[nodiscard]]
constexpr float iblMaxPrefilterLod(std::uint32_t mipLevels) noexcept {
    return (mipLevels > 1u) ? static_cast<float>(mipLevels - 1u) : 0.0f;
}

/// @brief IBL이 만드는 큐브맵 이미지의 면 수이다.
inline constexpr std::uint32_t kIblCubemapFaceCount = 6;

/// @brief IBL 출력 세 이미지의 공통 형식이다 (5-D3).
///
/// storage 기록(imageStore)과 scene·sky 샘플링이 같은 형식을 쓴다. BRDF LUT도
/// r=scale, g=bias, b=0, a=1로 기록하며 기존 셰이더의 `.rg` 샘플링은 그대로 유효하다.
inline constexpr rhi::Format kIblFormat = rhi::Format::R32G32B32A32Sfloat;

/// @brief IBLProbe가 만드는 텍스처 해상도·샘플·GPU 생성 셰이더 설정이다.
struct IBLProbeDesc {
    /// @brief IBL 기여를 켤지 여부이다. false면 GPU 패스가 1x1 zero 자원에 0을 기록한다.
    bool enabled{false};

    /// @brief irradiance map 한 면의 해상도이다.
    std::uint32_t irradianceSize{32};

    /// @brief pre-filtered map 밉 0 한 면의 해상도이다.
    std::uint32_t prefilterSize{128};

    /// @brief pre-filtered map 밉 단계 수이다.
    std::uint32_t prefilterMipLevels{5};

    /// @brief BRDF LUT 한 변의 해상도이다.
    std::uint32_t brdfLutSize{512};

    /// @brief irradiance 적분 샘플 수이다.
    std::uint32_t irradianceSamples{64};

    /// @brief prefilter 적분 샘플 수이다.
    std::uint32_t prefilterSamples{64};

    /// @brief BRDF LUT 적분 샘플 수이다.
    std::uint32_t brdfSamples{64};

    /// @brief irradiance 큐브맵을 구우는 compute 셰이더 SPIR-V이다 (5-D3).
    std::span<const std::uint32_t> irradianceShader;

    /// @brief pre-filtered 큐브맵 밉 체인을 구우는 compute 셰이더 SPIR-V이다 (5-D3).
    std::span<const std::uint32_t> prefilterShader;

    /// @brief BRDF LUT를 구우는 compute 셰이더 SPIR-V이다 (5-D3).
    std::span<const std::uint32_t> brdfLutShader;
};

/**
 * @brief 정적 환경 큐브맵·BRDF LUT의 GPU 자원과 descriptor를 소유한다 (5-D1, 5-D3).
 *
 * 생성 시에는 persistent 이미지·뷰·샘플러·descriptor set·compute 파이프라인만 만든다.
 * 픽셀 데이터의 CPU 적분과 동기 업로드는 하지 않는다 — 첫 프레임 그래프의 GPU IBL
 * 패스(recordIrradiancePass/recordPrefilterPass/recordBrdfPass)가 세 이미지에
 * 1회 기록하고, 이후 프레임은 Sampled 상태로 읽기만 한다.
 *
 * 이 객체보다 오래 사는 Device가 필요하며, 이를 참조하는 ScenePass·EnvironmentPass의
 * pipeline layout(set 5·스카이 set 0)보다 먼저 만들어지고 나중에 파괴되어야 한다.
 */
class IBLProbe {
public:
    IBLProbe(const rhi::Device& device, const IBLProbeDesc& desc);
    ~IBLProbe();

    IBLProbe(const IBLProbe&) = delete;
    IBLProbe& operator=(const IBLProbe&) = delete;
    IBLProbe(IBLProbe&&) = delete;
    IBLProbe& operator=(IBLProbe&&) = delete;

    /// @brief GPU 자원과 descriptor를 해제한다. 여러 번 불러도 안전하다.
    void destroy() noexcept;

    [[nodiscard]]
    const rhi::DescriptorSetLayout& sceneLayout() const noexcept {
        return sceneLayout_;
    }

    [[nodiscard]]
    const rhi::DescriptorSet& sceneSet() const noexcept {
        return sceneSet_;
    }

    [[nodiscard]]
    const rhi::DescriptorSetLayout& skyCubemapLayout() const noexcept {
        return skyLayout_;
    }

    [[nodiscard]]
    const rhi::DescriptorSet& skyCubemapSet() const noexcept {
        return skySet_;
    }

    [[nodiscard]]
    bool enabled() const noexcept {
        return enabled_;
    }

    /// @brief 자원·파이프라인이 만들어져 GPU IBL 패스를 기록할 수 있는지 여부이다 (5-D3).
    ///
    /// 생성 셰이더가 비어 있으면 false이며, Renderer는 set 5 바인딩·cubemap 스카이·
    /// IBL 패스 선언을 모두 건너뛴다.
    [[nodiscard]]
    bool ready() const noexcept {
        return ready_;
    }

    /// @brief pre-filtered cubemap의 실제 최대 LOD이다.
    [[nodiscard]]
    float maxPrefilterLod() const noexcept {
        return maxPrefilterLod_;
    }

    [[nodiscard]]
    std::uint64_t gpuBytes() const noexcept {
        return gpuBytes_;
    }

    /// @brief pre-filtered cubemap의 클램프된 밉 단계 수이다 (그래프 import용, 5-D3).
    [[nodiscard]]
    std::uint32_t prefilterMipLevels() const noexcept {
        return prefilterMipLevels_;
    }

    // --- 그래프 import/배리어가 찾는 이미지·뷰 창구 (5-D3) ---

    [[nodiscard]]
    rhi::Image irradianceImage() const noexcept {
        return irradianceImage_.image;
    }

    [[nodiscard]]
    rhi::Image prefilteredImage() const noexcept {
        return prefilteredImage_.image;
    }

    [[nodiscard]]
    rhi::Image brdfLutImage() const noexcept {
        return brdfLutImage_.image;
    }

    [[nodiscard]]
    const rhi::ImageView& irradianceView() const noexcept {
        return irradianceView_;
    }

    [[nodiscard]]
    const rhi::ImageView& prefilteredView() const noexcept {
        return prefilteredView_;
    }

    [[nodiscard]]
    const rhi::ImageView& brdfLutView() const noexcept {
        return brdfLutView_;
    }

    // --- GPU IBL 패스 기록 (그래프 패스 콜백/폴백에서 호출, 5-D3) ---

    /// @brief irradiance 큐브맵 여섯 면에 dispatch를 기록한다. 이미지가 General layout이어야 한다.
    void recordIrradiancePass(rhi::CommandEncoder& encoder) const;

    /// @brief pre-filtered 큐브맵 밉 체인 전체에 dispatch를 기록한다. 이미지가 General layout이어야 한다.
    void recordPrefilterPass(rhi::CommandEncoder& encoder) const;

    /// @brief BRDF LUT에 dispatch를 기록한다. 이미지가 General layout이어야 한다.
    void recordBrdfPass(rhi::CommandEncoder& encoder) const;

    /**
     * @brief 배리어까지 포함해 세 이미지에 생성을 한 번에 기록한다 (그래프 폴백용, 5-D3).
     *
     * 세 이미지를 Undefined→General로 옮겨 dispatch하고 다시 ShaderReadOnlyOptimal로
     * 돌려 씬·스카이 샘플링 계약을 맞춘다. 그래프 경로에서는 그래프가 배리어를
     * 기록하므로 이 메서드를 쓰지 않는다.
     */
    void recordGenerationFromUndefined(rhi::CommandEncoder& encoder) const;

private:
    const rhi::Device& device_;
    bool enabled_{false};
    bool ready_{false};
    bool destroyed_{false};
    std::uint64_t gpuBytes_{0};
    float maxPrefilterLod_{0.0f};

    std::uint32_t irradianceSize_{1};
    std::uint32_t prefilterSize_{1};
    std::uint32_t prefilterMipLevels_{1};
    std::uint32_t brdfLutSize_{1};
    std::uint32_t irradianceSamples_{1};
    std::uint32_t prefilterSamples_{1};
    std::uint32_t brdfSamples_{1};

    rhi::DescriptorSetLayout sceneLayout_{};
    rhi::DescriptorSetLayout skyLayout_{};
    rhi::DescriptorSetLayout storageLayout_{};
    rhi::DescriptorPool pool_{};
    rhi::DescriptorSet sceneSet_{};
    rhi::DescriptorSet skySet_{};

    /// @brief 면별 irradiance storage 기록용 set이다. 색인은 면 번호다 (5-D3).
    std::array<rhi::DescriptorSet, kIblCubemapFaceCount> irradianceFaceSets_{};

    /// @brief 밉·면별 pre-filtered storage 기록용 set이다. 색인은 mip*6+face다 (5-D3).
    std::vector<rhi::DescriptorSet> prefilterFaceSets_{};

    /// @brief BRDF LUT storage 기록용 set이다 (5-D3).
    rhi::DescriptorSet brdfSet_{};

    rhi::ImageAllocation irradianceImage_{};

    /// @brief 씬 set 5와 GPU 생성이 같이 쓰는 샘플링용 큐브 뷰이다.
    rhi::ImageView irradianceView_{};

    /// @brief 면별 irradiance storage 기록용 2D 뷰이다 (5-D3).
    std::array<rhi::ImageView, kIblCubemapFaceCount> irradianceFaceViews_{};

    rhi::ImageAllocation prefilteredImage_{};

    /// @brief 전체 밉을 샘플링하는 큐브 뷰이다. 씬 set 5·스카이 set 0이 쓴다.
    rhi::ImageView prefilteredView_{};

    /// @brief 밉·면별 pre-filtered storage 기록용 2D 뷰이다. 색인은 mip*6+face다 (5-D3).
    std::vector<rhi::ImageView> prefilterFaceViews_{};

    rhi::ImageAllocation brdfLutImage_{};
    rhi::ImageView brdfLutView_{};

    rhi::Sampler iblSampler_{};
    rhi::Sampler lutSampler_{};

    rhi::Shader irradianceShader_{};
    rhi::Shader prefilterShader_{};
    rhi::Shader brdfLutShader_{};
    rhi::ComputePipeline irradiancePipeline_{};
    rhi::ComputePipeline prefilterPipeline_{};
    rhi::ComputePipeline brdfLutPipeline_{};
};

} // namespace nxt::renderer
