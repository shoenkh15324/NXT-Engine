#include <doctest/doctest.h>
#include <nxt/renderer/passes/frame_uniforms.hpp>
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
using nxt::renderer::kBindlessTextureCapacity;
using nxt::renderer::kFrameUniformSet;
using nxt::renderer::perTextureBaseColorTextureBinding;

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

TEST_CASE("base color texture binds at set 1 binding 0 in the fragment stage") {
    // scene.frag의 layout(set = 1, binding = 0) uniform sampler2D와 같아야 한다 (4-B2).
    CHECK(kBaseColorTextureSet == 1);
    CHECK(kBaseColorTextureBinding == 0);
    CHECK(kBaseColorTextureSet != kFrameUniformSet);

    const auto binding = baseColorTextureBinding();
    CHECK(binding.binding == kBaseColorTextureBinding);
    CHECK(binding.type == DescriptorType::CombinedImageSampler);
    CHECK(binding.stage == ShaderStage::Fragment);
    CHECK(binding.count == kBindlessTextureCapacity);

    // 5-A4: bindless를 끄면 같은 set/binding의 단일 sampler2D layout을 쓴다.
    const auto perTexture = perTextureBaseColorTextureBinding();
    CHECK(perTexture.binding == kBaseColorTextureBinding);
    CHECK(perTexture.type == DescriptorType::CombinedImageSampler);
    CHECK(perTexture.stage == ShaderStage::Fragment);
    CHECK(perTexture.count == 1);
}
