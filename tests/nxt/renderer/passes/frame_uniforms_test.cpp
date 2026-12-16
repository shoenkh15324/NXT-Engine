#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/math/mat4.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/frame_context.hpp>
#include <nxt/renderer/passes/frame_uniforms.hpp>
#include <type_traits>

namespace {

using nxt::math::Mat4;
using nxt::math::Vec3;
using nxt::renderer::FrameContext;
using nxt::renderer::FrameUniforms;
using nxt::renderer::kFrameUniformBinding;
using nxt::renderer::kFrameUniformSet;
using nxt::renderer::kFrameUniformSize;
using nxt::renderer::kFrameUniformSlots;
using nxt::renderer::makeFrameUniforms;

void checkMatrixNear(const Mat4& actual, const Mat4& expected) {
    for (std::uint32_t column = 0; column < 4; ++column) {
        for (std::uint32_t row = 0; row < 4; ++row) {
            CHECK(actual(row, column) == doctest::Approx(expected(row, column)));
        }
    }
}

} // namespace

TEST_CASE("프레임 공통 uniform은 std140 240바이트 배치를 지킨다 (4-B2)") {
    // scene.vert의 layout(set = 0, binding = 0) uniform FrameUniforms와 같아야 한다.
    CHECK(sizeof(FrameUniforms) == 240);
    CHECK(alignof(FrameUniforms) == 16);
    CHECK(offsetof(FrameUniforms, view) == 0);
    CHECK(offsetof(FrameUniforms, projection) == 64);
    CHECK(offsetof(FrameUniforms, viewProjection) == 128);
    CHECK(offsetof(FrameUniforms, lightDirection) == 192);
    CHECK(offsetof(FrameUniforms, lightColor) == 208);
    CHECK(offsetof(FrameUniforms, cameraPosition) == 224);
    CHECK(kFrameUniformSize == 240);
    CHECK(kFrameUniformSet == 0);
    CHECK(kFrameUniformBinding == 0);
    CHECK(kFrameUniformSlots > 3);
    CHECK(std::is_trivially_copyable_v<FrameUniforms>);
}

TEST_CASE("makeFrameUniforms는 viewProjection과 카메라 위치를 채운다 (4-B2)") {
    FrameContext context{};
    // view가 월드 원점을 (10, 0, 0)으로 옮기므로 카메라는 월드 (-10, 0, 0)에 있다.
    context.view = nxt::math::translation(Vec3{10.0f, 0.0f, 0.0f});
    context.projection = nxt::math::perspective(1.0f, 1.0f, 0.1f, 100.0f);

    const FrameUniforms uniforms = makeFrameUniforms(context);

    checkMatrixNear(uniforms.view, context.view);
    checkMatrixNear(uniforms.projection, context.projection);
    // 곱셈 순서가 projection × view이다 (view × projection이면 translation과 교환되지 않는다).
    checkMatrixNear(uniforms.viewProjection, context.projection * context.view);
    CHECK(uniforms.cameraPosition[0] == doctest::Approx(-10.0f));
    CHECK(uniforms.cameraPosition[1] == doctest::Approx(0.0f));
    CHECK(uniforms.cameraPosition[2] == doctest::Approx(0.0f));
    CHECK(uniforms.cameraPosition[3] == doctest::Approx(0.0f));
}
