#pragma once

#include <cstdint>
#include <nxt/graphics/rhi/rhi.hpp>

namespace nxt::renderer {

namespace rhi = ::nxt::graphics::rhi;

/**
 * @brief base color 텍스처가 놓이는 descriptor set 번호이다.
 *
 * triangle.frag의 `layout(set = 0, ...)`과 같아야 한다.
 */
inline constexpr std::uint32_t kBaseColorTextureSet = 0;

/// @brief base color 텍스처의 binding 번호이다. triangle.frag와 같아야 한다.
inline constexpr std::uint32_t kBaseColorTextureBinding = 0;

/**
 * @brief 2-B base color sampler의 RHI 설정이다.
 *
 * `assets::texture::kBaseColorSampler`와 1:1이다: mag Linear, min Linear,
 * 밉 선택 Linear, wrap Repeat. 계약의 나머지 필터 조합(Nearest 계열)과
 * anisotropy·compare는 2-B 범위 밖이라 옮기지 않는다.
 */
[[nodiscard]]
constexpr rhi::SamplerDesc baseColorSamplerDesc() noexcept {
    return rhi::SamplerDesc{
        .magFilter = rhi::Filter::Linear,
        .minFilter = rhi::Filter::Linear,
        .mipmapMode = rhi::MipmapMode::Linear,
        .addressU = rhi::AddressMode::Repeat,
        .addressV = rhi::AddressMode::Repeat,
    };
}

/// @brief base color 텍스처 하나를 받는 descriptor set layout의 binding이다.
[[nodiscard]]
constexpr rhi::DescriptorBinding baseColorTextureBinding() noexcept {
    return rhi::DescriptorBinding{
        .binding = kBaseColorTextureBinding,
        .type = rhi::DescriptorType::CombinedImageSampler,
        .stage = rhi::ShaderStage::Fragment,
    };
}

} // namespace nxt::renderer
