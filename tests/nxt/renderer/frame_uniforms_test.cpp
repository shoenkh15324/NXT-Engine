#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/renderer/passes/frame_uniforms.hpp>

namespace {

using nxt::graphics::rhi::DescriptorType;
using nxt::graphics::rhi::ShaderStage;
using nxt::renderer::frameUniformBinding;
using nxt::renderer::FrameUniformData;
using nxt::renderer::kFrameUniformBinding;
using nxt::renderer::kFrameUniformSet;

} // namespace

TEST_CASE("프레임 uniform 데이터는 버텍스 셰이더 단계에서 세트 1의 바인딩 0에 연결된다.") {
    // triangle.vert의 layout(set = 1, binding = 0) uniform FrameUniforms와 같아야 한다.
    CHECK(kFrameUniformSet == 1);
    CHECK(kFrameUniformBinding == 0);

    const auto binding = frameUniformBinding();
    CHECK(binding.binding == kFrameUniformBinding);
    CHECK(binding.type == DescriptorType::UniformBuffer);
    CHECK(binding.stage == ShaderStage::Vertex);
}

TEST_CASE("프레임 uniform 데이터는 std140의 mat4 메모리 레이아웃과 일치한다.") {
    CHECK(sizeof(FrameUniformData) == 128);
    CHECK(offsetof(FrameUniformData, view) == 0);
    CHECK(offsetof(FrameUniformData, projection) == 64);
}
