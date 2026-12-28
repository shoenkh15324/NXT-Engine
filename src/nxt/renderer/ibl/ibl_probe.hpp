#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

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

    [[nodiscard]]
    std::uint64_t gpuBytes() const noexcept {
        return gpuBytes_;
    }

private:
    const rhi::Device& device_;
    bool enabled_{false};
    std::uint64_t gpuBytes_{0};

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
