#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/renderer/passes/scene/object_push_constants.hpp>
#include <type_traits>

namespace {

using nxt::renderer::IndirectDrawConstants;
using nxt::renderer::kIndirectDrawPushConstantSize;
using nxt::renderer::kObjectPushConstantSize;
using nxt::renderer::kObjectSpaceClip;
using nxt::renderer::kObjectSpaceWorld;
using nxt::renderer::kPerTextureObjectPushConstantSize;
using nxt::renderer::ObjectPushConstants;
using nxt::renderer::PerTextureObjectPushConstants;

} // namespace

TEST_CASE("오브젝트 push constant는 변환과 배열 인덱스를 80바이트에 담는다 (5-A2)") {
    // scene.vert의 layout(push_constant) uniform ObjectPushConstants와 같아야 한다.
    CHECK(sizeof(ObjectPushConstants) == 80);
    CHECK(offsetof(ObjectPushConstants, transform) == 0);
    CHECK(offsetof(ObjectPushConstants, indices) == 64);
    CHECK(alignof(ObjectPushConstants) == 16);
    CHECK(kObjectPushConstantSize == 80);
    CHECK(kObjectSpaceWorld == 0u);
    CHECK(kObjectSpaceClip == 1u);
    CHECK(std::is_trivially_copyable_v<ObjectPushConstants>);
}

TEST_CASE("per-texture 오브젝트 push constant는 변환·색·파라미터를 96바이트에 담는다 (5-A4)") {
    CHECK(sizeof(PerTextureObjectPushConstants) == 96);
    CHECK(offsetof(PerTextureObjectPushConstants, transform) == 0);
    CHECK(offsetof(PerTextureObjectPushConstants, color) == 64);
    CHECK(offsetof(PerTextureObjectPushConstants, params) == 80);
    CHECK(alignof(PerTextureObjectPushConstants) == 16);
    CHECK(kPerTextureObjectPushConstantSize == 96);
    CHECK(std::is_trivially_copyable_v<PerTextureObjectPushConstants>);
}

TEST_CASE("다중 간접 draw push constant는 세그먼트 레코드 기준만 4바이트에 담는다 (5-C5)") {
    CHECK(sizeof(IndirectDrawConstants) == 4);
    CHECK(offsetof(IndirectDrawConstants, recordBase) == 0);
    CHECK(alignof(IndirectDrawConstants) == 4);
    CHECK(kIndirectDrawPushConstantSize == 4);
    CHECK(std::is_trivially_copyable_v<IndirectDrawConstants>);
}
