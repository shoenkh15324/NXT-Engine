#include "support/fake_thread_source.hpp"

#include <atomic>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <vector>

namespace {

using nxt::core::jobs::Scheduler;
using nxt::core::jobs::StdThreadSource;
using nxt::test::FakeThreadSource;

} // namespace

TEST_CASE("Scheduler는 라운드 로빈으로 잡을 나눠 준다.") {
    FakeThreadSource source;
    Scheduler scheduler(2, 4);
    std::vector<int> order;

    CHECK_FALSE(scheduler.running());
    CHECK(scheduler.workerCount() == 2);

    scheduler.start(source);
    CHECK(scheduler.running());

    for (int i = 0; i < 4; ++i) {
        scheduler.submit([&order, i] { order.push_back(i); });
    }

    // fake source는 스레드를 만들지 않는다. stop() 뒤에 worker 루프를 직접 돌린다.
    scheduler.stop();

    // worker 0은 0, 2번을 받고 worker 1은 1, 3번을 받는다.
    source.body(0)();
    CHECK(order == std::vector<int>{0, 2});

    source.body(1)();
    CHECK(order == std::vector<int>{0, 2, 1, 3});

    scheduler.waitIdle();
    scheduler.join();
    CHECK_FALSE(scheduler.running());
}

TEST_CASE("Scheduler는 제출이 없으면 waitIdle에서 즉시 반환한다.") {
    FakeThreadSource source;
    Scheduler scheduler(1, 4);

    scheduler.start(source);
    scheduler.waitIdle(); // 제출한 잡이 없다.

    scheduler.stop();
    source.body(0)();
    scheduler.join();
}

TEST_CASE("Scheduler는 waitIdle로 배치 경계를 지킨다.") {
    constexpr std::uint32_t kBatch = 500;

    StdThreadSource source;
    Scheduler scheduler(2, 64);
    std::atomic<std::uint32_t> runs{0};

    scheduler.start(source);

    for (std::uint32_t i = 0; i < kBatch; ++i) {
        scheduler.submit([&runs] { runs.fetch_add(1, std::memory_order_relaxed); });
    }
    scheduler.waitIdle();
    CHECK(runs.load(std::memory_order_relaxed) == kBatch);

    // 두 번째 배치도 이전 배치와 섞이지 않고 자기 것만 기다린다.
    for (std::uint32_t i = 0; i < kBatch; ++i) {
        scheduler.submit([&runs] { runs.fetch_add(1, std::memory_order_relaxed); });
    }
    scheduler.waitIdle();
    CHECK(runs.load(std::memory_order_relaxed) == kBatch * 2);

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("Scheduler는 worker 3개에 잡을 라운드 로빈으로 나눈다.") {
    FakeThreadSource source;
    Scheduler scheduler(3, 8);
    std::vector<int> order;

    scheduler.start(source);
    for (int i = 0; i < 7; ++i) {
        scheduler.submit([&order, i] { order.push_back(i); });
    }
    scheduler.stop();

    // 0·3·6 → worker 0, 1·4 → worker 1, 2·5 → worker 2
    source.body(2)();
    CHECK(order == std::vector<int>{2, 5});

    source.body(1)();
    CHECK(order == std::vector<int>{2, 5, 1, 4});

    source.body(0)();
    CHECK(order == std::vector<int>{2, 5, 1, 4, 0, 3, 6});

    scheduler.waitIdle();
    scheduler.join();
}
