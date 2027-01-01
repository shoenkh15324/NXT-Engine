#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/math/aabb.hpp>
#include <nxt/math/vec3.hpp>
#include <nxt/renderer/passes/shadow/shadow_pass.hpp>
#include <nxt/renderer/shadow/shadow_matrix.hpp>

namespace {

using nxt::math::Aabb;
using nxt::math::Vec3;
using nxt::renderer::buildDirectionalShadowMatrix;
using nxt::renderer::kShadowMapFormat;
using nxt::renderer::shadowSamplerDesc;

constexpr Vec3 kDefaultLightDirection{0.408f, 0.816f, 0.408f};

} // namespace

TEST_CASE("방향광 그림자 행렬이 씬 AABB 전체를 덮는다 (4-C1)") {
    const Aabb bounds{.min = {-2.0f, 0.0f, -2.0f}, .max = {2.0f, 3.0f, 2.0f}};
    const nxt::renderer::ShadowMatrix matrix = buildDirectionalShadowMatrix(bounds, kDefaultLightDirection, 2048u);

    REQUIRE(matrix.valid);
    CHECK(matrix.nearPlane > 0.0f);
    CHECK(matrix.farPlane > matrix.nearPlane);
    CHECK(matrix.texelWidth > 0.0f);
    CHECK(matrix.texelHeight > 0.0f);

    const Vec3 corners[8]{
        {bounds.min.x, bounds.min.y, bounds.min.z}, {bounds.max.x, bounds.min.y, bounds.min.z},
        {bounds.min.x, bounds.max.y, bounds.min.z}, {bounds.max.x, bounds.max.y, bounds.min.z},
        {bounds.min.x, bounds.min.y, bounds.max.z}, {bounds.max.x, bounds.min.y, bounds.max.z},
        {bounds.min.x, bounds.max.y, bounds.max.z}, {bounds.max.x, bounds.max.y, bounds.max.z},
    };
    for (const Vec3& corner : corners) {
        const Vec3 clip = nxt::math::transformPoint(matrix.viewProjection, corner);
        CHECK(clip.x >= -1.001f);
        CHECK(clip.x <= 1.001f);
        CHECK(clip.y >= -1.001f);
        CHECK(clip.y <= 1.001f);
        CHECK(clip.z >= -0.001f);
        CHECK(clip.z <= 1.001f);
    }
}

TEST_CASE("방향광 그림자 행렬은 서브텍셀 이동에서 같은 텍셀에 스냅된다 (4-C1)") {
    // 수직 광원: 광원 공간 X축이 World Z축에 대응한다.
    const Vec3 lightDirection{0.0f, 1.0f, 0.0f};
    const Aabb base{.min = {-2.0f, -1.0f, -2.0f}, .max = {2.0f, 3.0f, 2.0f}};
    const nxt::renderer::ShadowMatrix first = buildDirectionalShadowMatrix(base, lightDirection, 2048u);
    REQUIRE(first.valid);

    // World Z만 서브텍셀 이동한다. Y(광원 깊이)는 그대로이므로 view도 같고
    // 스냅된 projection도 같은 텍셀에 남아야 한다.
    const float shift = first.texelWidth * 0.1f;
    const Aabb shifted{.min = {base.min.x, base.min.y, base.min.z + shift},
                       .max = {base.max.x, base.max.y, base.max.z + shift}};
    const nxt::renderer::ShadowMatrix second = buildDirectionalShadowMatrix(shifted, lightDirection, 2048u);
    REQUIRE(second.valid);

    for (std::uint32_t column = 0; column < 4; ++column) {
        for (std::uint32_t row = 0; row < 4; ++row) {
            CHECK(second.viewProjection(row, column) == doctest::Approx(first.viewProjection(row, column)));
        }
    }
}

TEST_CASE("그림자 맵 메모리 추정은 해상도 제곱 × 8바이트이다 (4-C4)") {
    CHECK(nxt::renderer::shadowMapMemoryBytes(0u) == 0ull);
    CHECK(nxt::renderer::shadowMapMemoryBytes(1024u) == 8ull * 1024ull * 1024ull);
    CHECK(nxt::renderer::shadowMapMemoryBytes(2048u) == 32ull * 1024ull * 1024ull);
    CHECK(nxt::renderer::shadowMapMemoryBytes(4096u) == 128ull * 1024ull * 1024ull);
}

TEST_CASE("그림자 비교 샘플러는 clamp-to-edge와 비교 연산을 쓴다 (4-C1)") {
    const auto desc = shadowSamplerDesc();
    CHECK(desc.magFilter == nxt::graphics::rhi::Filter::Nearest);
    CHECK(desc.minFilter == nxt::graphics::rhi::Filter::Nearest);
    CHECK(desc.mipmapMode == nxt::graphics::rhi::MipmapMode::Nearest);
    CHECK(desc.addressU == nxt::graphics::rhi::AddressMode::ClampToEdge);
    CHECK(desc.addressV == nxt::graphics::rhi::AddressMode::ClampToEdge);
    CHECK(desc.compareEnabled);
    CHECK(desc.compareOp == nxt::graphics::rhi::CompareOp::LessOrEqual);
    CHECK(kShadowMapFormat == nxt::graphics::rhi::Format::D32SFloatS8Uint);
}
