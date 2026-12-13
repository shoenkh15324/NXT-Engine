#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/renderer/passes/object_push_constants.hpp>
#include <type_traits>

namespace {

using nxt::renderer::kObjectPushConstantSize;
using nxt::renderer::ObjectPushConstants;

} // namespace

TEST_CASE("오브젝트 push constant는 uMVP를 첫 64바이트에 둔다") {
    // triangle.vert의 layout(push_constant) uniform ObjectPushConstants와 같아야 한다.
    CHECK(sizeof(ObjectPushConstants) == 96);
    CHECK(offsetof(ObjectPushConstants, mvp) == 0);
    CHECK(offsetof(ObjectPushConstants, color) == 64);
    CHECK(offsetof(ObjectPushConstants, params) == 80);
    CHECK(alignof(ObjectPushConstants) == 16);
    CHECK(kObjectPushConstantSize == 96);
    CHECK(std::is_trivially_copyable_v<ObjectPushConstants>);
}
