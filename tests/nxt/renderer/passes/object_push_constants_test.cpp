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

TEST_CASE("오브젝트 push constant는 uTransform과 공간 표시를 96바이트에 담는다 (4-B2)") {
    // scene.vert의 layout(push_constant) uniform ObjectPushConstants와 같아야 한다.
    CHECK(sizeof(ObjectPushConstants) == 96);
    CHECK(offsetof(ObjectPushConstants, transform) == 0);
    CHECK(offsetof(ObjectPushConstants, color) == 64);
    CHECK(offsetof(ObjectPushConstants, params) == 80);
    CHECK(alignof(ObjectPushConstants) == 16);
    CHECK(kObjectPushConstantSize == 96);
    CHECK(kObjectSpaceWorld == 0.0f);
    CHECK(kObjectSpaceClip == 1.0f);
    CHECK(std::is_trivially_copyable_v<ObjectPushConstants>);
}
