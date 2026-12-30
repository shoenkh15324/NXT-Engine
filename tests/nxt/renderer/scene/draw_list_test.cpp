#include <algorithm>
#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/core/jobs/parallel.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <nxt/math/aabb.hpp>
#include <nxt/math/frustum.hpp>
#include <nxt/math/mat4.hpp>
#include <nxt/renderer/scene/draw_list.hpp>
#include <nxt/renderer/world/world.hpp>
#include <span>
#include <vector>

namespace {

namespace jobs = ::nxt::core::jobs;
namespace math = ::nxt::math;
namespace renderer = ::nxt::renderer;

/// @brief 청크 슬롯이 캐시 라인을 공유하지 않는지 컴파일 시점에 고정한다.
static_assert(alignof(renderer::DrawListChunk) >= 64);
static_assert((sizeof(renderer::DrawListChunk) % 64) == 0);

/**
 * @brief 테스트가 끝날 때 worker를 정지 · join하는 스케줄러이다.
 *
 * CHECK가 실패해도 doctest는 계속 진행하므로, 정리를 소멸자에 두어 stop/join을
 * 빠뜨리지 않게 한다.
 */
class TestScheduler final {
public:
    explicit TestScheduler(std::size_t workerCount) : scheduler_(workerCount, 64) {
        scheduler_.start(source_);
    }

    ~TestScheduler() {
        scheduler_.stop();
        scheduler_.join();
    }

    TestScheduler(const TestScheduler&) = delete;
    TestScheduler& operator=(const TestScheduler&) = delete;
    TestScheduler(TestScheduler&&) = delete;
    TestScheduler& operator=(TestScheduler&&) = delete;

    [[nodiscard]]
    jobs::Scheduler& get() noexcept {
        return scheduler_;
    }

private:
    /// @brief 스레드를 만드는 source이다. scheduler_보다 오래 산다.
    jobs::StdThreadSource source_;

    /// @brief 정지 · join 대상이다.
    jobs::Scheduler scheduler_;
};

/**
 * @brief 짝수 index는 프러스텀 안, 홀수 index는 밖에 두는 월드를 만든다.
 *
 * clip-space 프러스텀은 [-1, 1] x [-1, 1] x [0, 1]이므로 x = 2는 항상 바깥이다.
 *
 * @param[in] count 오브젝트 수.
 * @return 채운 월드.
 */
renderer::World makeWorld(std::size_t count) {
    renderer::World world;
    for (std::size_t index = 0; index < count; ++index) {
        const float x = ((index % 2) == 0) ? 0.0f : 2.0f;
        world.add(renderer::WorldObject{
            .bounds = math::Aabb{.min = math::Vec3{x, 0.0f, 0.5f}, .max = math::Vec3{x + 0.1f, 0.1f, 0.6f}},
        });
    }
    return world;
}

/// @brief DrawList의 포인터를 비교하기 쉬운 vector로 옮긴다.
std::vector<const renderer::WorldObject*> pointersOf(const renderer::DrawList& list) {
    const std::span<const renderer::WorldObject* const> objects = list.objects();
    return {objects.begin(), objects.end()};
}

} // namespace

TEST_CASE("병렬 컬링은 순차 컬링과 같은 목록을 만든다.") {
    const math::Frustum frustum = math::Frustum::clipSpace();
    const renderer::World world = makeWorld(1'000);

    for (const std::size_t workers : {std::size_t{1}, std::size_t{3}}) {
        TestScheduler test{workers};

        for (const bool cullingEnabled : {false, true}) {
            renderer::DrawList expected;
            renderer::buildDrawList(world, frustum, cullingEnabled, expected);

            renderer::DrawList actual;
            std::vector<renderer::DrawListChunk> chunks;
            renderer::buildDrawList(world, frustum, cullingEnabled, test.get(), chunks, actual);

            const std::vector<const renderer::WorldObject*> actualPointers = pointersOf(actual);
            const std::vector<const renderer::WorldObject*> expectedPointers = pointersOf(expected);
            CHECK(actualPointers.size() == expectedPointers.size());
            CHECK(std::equal(actualPointers.begin(), actualPointers.end(), expectedPointers.begin()));
            CHECK(actual.size() == (cullingEnabled ? 500 : 1'000));
        }
    }
}

TEST_CASE("빈 월드는 청크를 만들지 않고 이전 목록을 비운다.") {
    TestScheduler test(2);
    const math::Frustum frustum = math::Frustum::clipSpace();

    const renderer::World world = makeWorld(100);
    renderer::DrawList output;
    std::vector<renderer::DrawListChunk> chunks;
    renderer::buildDrawList(world, frustum, false, test.get(), chunks, output);
    REQUIRE(output.size() == 100);
    REQUIRE(!chunks.empty());

    const renderer::World empty;
    renderer::buildDrawList(empty, frustum, false, test.get(), chunks, output);

    CHECK(output.empty());
}

TEST_CASE("같은 월드를 다시 컬링해도 결과가 같다.") {
    TestScheduler test(2);
    const math::Frustum frustum = math::Frustum::clipSpace();
    const renderer::World world = makeWorld(1'000);

    renderer::DrawList output;
    std::vector<renderer::DrawListChunk> chunks;
    renderer::buildDrawList(world, frustum, true, test.get(), chunks, output);
    const std::vector<const renderer::WorldObject*> first = pointersOf(output);

    renderer::buildDrawList(world, frustum, true, test.get(), chunks, output);
    const std::vector<const renderer::WorldObject*> second = pointersOf(output);

    CHECK(second.size() == first.size());
    CHECK(std::equal(first.begin(), first.end(), second.begin()));
}

TEST_CASE("청크 슬롯은 프레임 사이에 재사용되고 줄지 않는다.") {
    TestScheduler test(2);
    const math::Frustum frustum = math::Frustum::clipSpace();

    renderer::DrawList output;
    std::vector<renderer::DrawListChunk> chunks;

    const renderer::World large = makeWorld(10'000);
    renderer::buildDrawList(large, frustum, false, test.get(), chunks, output);
    const std::size_t slots = chunks.size();
    CHECK(slots == jobs::parallelForChunkCount(test.get().workerCount(), large.objectCount()));

    const renderer::World small = makeWorld(3);
    renderer::buildDrawList(small, frustum, false, test.get(), chunks, output);

    CHECK(chunks.size() == slots);
    CHECK(output.size() == 3);
}

TEST_CASE("병렬 컬링은 100회 반복해도 순차 컬링과 같다.") {
    const math::Frustum frustum = math::Frustum::clipSpace();
    TestScheduler test{3};

    for (std::size_t round = 0; round < 100; ++round) {
        // 0(빈 월드)부터 5천 개까지 크기를 바꿔 청크 수 상한과 나머지 분배를 모두 지난다.
        const std::size_t count = (round * 53) % 5'000;
        const renderer::World world = makeWorld(count);
        const bool cullingEnabled = (round % 3) != 0;

        renderer::DrawList expected;
        renderer::buildDrawList(world, frustum, cullingEnabled, expected);

        renderer::DrawList actual;
        std::vector<renderer::DrawListChunk> chunks;
        renderer::buildDrawList(world, frustum, cullingEnabled, test.get(), chunks, actual);

        CAPTURE(round);
        CAPTURE(count);
        CAPTURE(cullingEnabled);
        REQUIRE(actual.size() == expected.size());

        const std::vector<const renderer::WorldObject*> actualPointers = pointersOf(actual);
        const std::vector<const renderer::WorldObject*> expectedPointers = pointersOf(expected);
        CHECK(actualPointers == expectedPointers);
    }
}

TEST_CASE("World 공간 오브젝트는 카메라 프러스텀으로 컬링한다.") {
    const math::Mat4 viewProjection =
        math::perspective(1.04719755f, 1.0f, 0.1f, 100.0f) *
        math::lookAt(math::Vec3{0.0f, 0.0f, 4.0f}, math::Vec3{0.0f, 0.0f, 0.0f}, math::Vec3{0.0f, 1.0f, 0.0f});
    const math::Frustum camera = math::Frustum::fromViewProjection(viewProjection);

    renderer::World world;
    world.add(renderer::WorldObject{
        .bounds = math::Aabb{.min = {-0.5f, -0.5f, -0.5f}, .max = {0.5f, 0.5f, 0.5f}},
        .space = renderer::ObjectSpace::World,
    });
    world.add(renderer::WorldObject{
        .bounds = math::Aabb{.min = {20.0f, 20.0f, 0.0f}, .max = {21.0f, 21.0f, 1.0f}},
        .space = renderer::ObjectSpace::World,
    });

    renderer::DrawList list;
    renderer::buildDrawList(world, camera, true, list);

    CHECK(list.size() == 1);
}

TEST_CASE("회전한 World 오브젝트는 보수적 AABB로 프러스텀 가장자리를 놓치지 않는다.") {
    const math::Mat4 viewProjection =
        math::perspective(1.04719755f, 1.0f, 0.1f, 100.0f) *
        math::lookAt(math::Vec3{0.0f, 0.0f, 4.0f}, math::Vec3{0.0f, 0.0f, 0.0f}, math::Vec3{0.0f, 1.0f, 0.0f});
    const math::Frustum camera = math::Frustum::fromViewProjection(viewProjection);

    const math::Aabb localBounds{.min = {-1.0f, -1.0f, 0.0f}, .max = {1.0f, 1.0f, 0.0f}};
    const math::Mat4 placement = math::translation(math::Vec3{4.7f, 0.0f, -2.0f});

    // 회전이 없으면 오른쪽 프러스텀 밖에 있다.
    const math::Aabb unrotated = math::transformed(localBounds, placement);
    REQUIRE_FALSE(math::intersects(unrotated, camera));

    // 45도 회전하면 왼쪽 모서리가 프러스텀 안으로 들어온다. 변환된 AABB는 그
    // 모서리를 감싸도록 커지므로 컬링은 오브젝트를 지우지 않아야 한다.
    const math::Aabb rotated = math::transformed(localBounds, placement * math::rotationZ(0.78539816f));
    REQUIRE(math::intersects(rotated, camera));

    renderer::World world;
    world.add(renderer::WorldObject{.bounds = rotated, .space = renderer::ObjectSpace::World});

    renderer::DrawList list;
    renderer::buildDrawList(world, camera, true, list);
    CHECK(list.size() == 1);
}
