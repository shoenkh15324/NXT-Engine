#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>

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

/// @brief IBLProbe가 만드는 텍스처 해상도·샘플 설정이다.
struct IBLProbeDesc {
    /// @brief IBL 기여를 켤지 여부이다. false면 0 데이터를 바인딩한다.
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
};

/**
 * @brief 정적 환경 큐브맵·BRDF LUT의 GPU 생명주기와 descriptor를 소유한다.
 *
 * assets가 만든 CPU 데이터를 업로드하고, 씬 패스용 set 5 layout/set과
 * 스카이박스용 samplerCube layout/set을 만든다. 이 객체보다 오래 사는
 * Device가 필요하며, 이를 참조하는 ScenePass/EnvironmentPass보다 먼저
 * 만들어지고 나중에 파괴되어야 한다.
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

    /// @brief pre-filtered cubemap의 실제 최대 LOD이다.
    [[nodiscard]]
    float maxPrefilterLod() const noexcept {
        return maxPrefilterLod_;
    }

    [[nodiscard]]
    std::uint64_t gpuBytes() const noexcept {
        return gpuBytes_;
    }

private:
    const rhi::Device& device_;
    bool enabled_{false};
    std::uint64_t gpuBytes_{0};
    float maxPrefilterLod_{0.0f};

    rhi::DescriptorSetLayout sceneLayout_{};
    rhi::DescriptorSetLayout skyLayout_{};
    rhi::DescriptorPool pool_{};
    rhi::DescriptorSet sceneSet_{};
    rhi::DescriptorSet skySet_{};

    rhi::ImageAllocation irradianceImage_{};
    rhi::ImageView irradianceView_{};
    rhi::ImageAllocation prefilteredImage_{};
    rhi::ImageView prefilteredView_{};
    rhi::ImageAllocation brdfLutImage_{};
    rhi::ImageView brdfLutView_{};

    rhi::Sampler iblSampler_{};
    rhi::Sampler lutSampler_{};
};

} // namespace nxt::renderer
