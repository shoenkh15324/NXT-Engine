#include <doctest/doctest.h>
#include <nxt/renderer/texture/texture_sampler.hpp>

namespace {

using nxt::graphics::rhi::AddressMode;
using nxt::graphics::rhi::DescriptorType;
using nxt::graphics::rhi::Filter;
using nxt::graphics::rhi::MipmapMode;
using nxt::graphics::rhi::ShaderStage;
using nxt::renderer::baseColorSamplerDesc;
using nxt::renderer::baseColorTextureBinding;
using nxt::renderer::kBaseColorTextureBinding;
using nxt::renderer::kBaseColorTextureSet;

} // namespace

TEST_CASE("base color sampler matches the 2-B contract") {
    // assets::texture::kBaseColorSampler: mag Linear, min LinearMipmapLinear, wrap Repeat.
    const auto desc = baseColorSamplerDesc();

    CHECK(desc.magFilter == Filter::Linear);
    CHECK(desc.minFilter == Filter::Linear);
    CHECK(desc.mipmapMode == MipmapMode::Linear);
    CHECK(desc.addressU == AddressMode::Repeat);
    CHECK(desc.addressV == AddressMode::Repeat);
}

TEST_CASE("base color texture binds at set 0 binding 0 in the fragment stage") {
    // triangle.frag의 layout(set = 0, binding = 0) uniform sampler2D와 같아야 한다.
    CHECK(kBaseColorTextureSet == 0);
    CHECK(kBaseColorTextureBinding == 0);

    const auto binding = baseColorTextureBinding();
    CHECK(binding.binding == kBaseColorTextureBinding);
    CHECK(binding.type == DescriptorType::CombinedImageSampler);
    CHECK(binding.stage == ShaderStage::Fragment);
}
