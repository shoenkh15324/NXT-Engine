#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/renderer/passes/object_push_constants.hpp>
#include <type_traits>

namespace {

using nxt::renderer::kObjectPushConstantSize;
using nxt::renderer::kObjectSpaceClip;
using nxt::renderer::kObjectSpaceWorld;
using nxt::renderer::ObjectPushConstants;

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
