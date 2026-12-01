#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event.hpp>
#include <nxt/core/event/event_queue.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <thread>
#include <vector>

namespace {

using nxt::core::event::Dispatcher;
using nxt::core::event::Event;
using nxt::core::event::EventFrameStats;
using nxt::core::event::EventQueue;
using nxt::core::event::makeEvent;
using nxt::core::jobs::Scheduler;
using nxt::core::jobs::StdThreadSource;

struct Ping {
    std::uint32_t id{0};
};

struct Pong {
    std::uint32_t id{0};
};

} // namespace

TEST_CASE("EventQueue는 capacity를 보존하고 처음에는 비어 있다.") {
    EventQueue queue(8);

    CHECK(queue.capacity() == 8);
    CHECK(queue.empty());
    CHECK(queue.size() == 0);
}

TEST_CASE("EventQueue는 발행한 이벤트를 순서대로 꺼내 디스패치한다.") {
    EventQueue queue(8);
    Dispatcher dispatcher;
    std::vector<std::uint32_t> ids;

    REQUIRE(dispatcher.addHandler<Ping>([&ids](const Ping& ping) { ids.push_back(ping.id); }));

    CHECK(queue.publish(makeEvent(Ping{1})));
    CHECK(queue.publish(makeEvent(Ping{2})));
    CHECK(queue.publish(makeEvent(Ping{3})));
    CHECK(queue.size() == 3);
    CHECK_FALSE(queue.empty());

    const EventFrameStats stats = queue.consume(dispatcher);

    CHECK(stats.published == 3);
    CHECK(stats.processed == 3);
    CHECK(stats.dispatched == 3);
    CHECK(stats.unregistered == 0);
    CHECK(stats.invalid == 0);
    CHECK(stats.dropped == 0);
    CHECK(ids == std::vector<std::uint32_t>{1, 2, 3});
    CHECK(queue.empty());
    CHECK(queue.size() == 0);
}

TEST_CASE("consume은 프레임마다 발행·처리 수를 따로 센다.") {
    EventQueue queue(8);
    Dispatcher dispatcher;

    REQUIRE(dispatcher.addHandler<Ping>([](const Ping&) {}));

    CHECK(queue.publish(makeEvent(Ping{1})));
    CHECK(queue.publish(makeEvent(Ping{2})));

    const EventFrameStats first = queue.consume(dispatcher);
    CHECK(first.published == 2);
    CHECK(first.processed == 2);
    CHECK(first.dispatched == 2);

    CHECK(queue.publish(makeEvent(Ping{3})));

    const EventFrameStats second = queue.consume(dispatcher);
    CHECK(second.published == 1);
    CHECK(second.processed == 1);
    CHECK(second.dispatched == 1);

    const EventFrameStats idle = queue.consume(dispatcher);
    CHECK(idle.published == 0);
    CHECK(idle.processed == 0);
    CHECK(idle.dispatched == 0);
}

TEST_CASE("미등록 타입과 무효 이벤트도 처리 수에 포함되고 각각 집계된다.") {
    EventQueue queue(8);
    Dispatcher dispatcher;
    std::size_t pings = 0;

    REQUIRE(dispatcher.addHandler<Ping>([&pings](const Ping&) { ++pings; }));

    CHECK(queue.publish(makeEvent(Ping{1})));
    CHECK(queue.publish(makeEvent(Pong{2})));
    CHECK(queue.publish(Event{}));

    const EventFrameStats stats = queue.consume(dispatcher);

    CHECK(stats.published == 3);
    CHECK(stats.processed == 3);
    CHECK(stats.dispatched == 1);
    CHECK(stats.unregistered == 1);
    CHECK(stats.invalid == 1);
    CHECK(pings == 1);
}

TEST_CASE("가득 차면 publish가 실패하고 dropped로 집계된다.") {
    EventQueue queue(2);
    Dispatcher dispatcher;

    REQUIRE(dispatcher.addHandler<Ping>([](const Ping&) {}));

    CHECK(queue.publish(makeEvent(Ping{1})));
    CHECK(queue.publish(makeEvent(Ping{2})));
    CHECK_FALSE(queue.publish(makeEvent(Ping{3})));

    const EventFrameStats stats = queue.consume(dispatcher);

    CHECK(stats.published == 2);
    CHECK(stats.processed == 2);
    CHECK(stats.dispatched == 2);
    CHECK(stats.dropped == 1);

    // 큐를 비운 뒤에는 다시 발행할 수 있다.
    CHECK(queue.publish(makeEvent(Ping{4})));
    const EventFrameStats next = queue.consume(dispatcher);
    CHECK(next.published == 1);
    CHECK(next.processed == 1);
    CHECK(next.dropped == 0);
}

TEST_CASE("여러 worker가 발행한 이벤트를 waitIdle 뒤 한 번에 처리한다.") {
    constexpr std::uint32_t kProducerCount = 4;
    constexpr std::uint32_t kPerProducer = 500;
    constexpr std::size_t kTotal = kProducerCount * kPerProducer;
    constexpr std::size_t kCapacity = 4096;

    EventQueue queue(kCapacity);
    Dispatcher dispatcher;
    std::vector<std::uint32_t> seen(kTotal, 0);

    REQUIRE(dispatcher.addHandler<Ping>([&seen](const Ping& ping) { ++seen[ping.id]; }));

    StdThreadSource source;
    Scheduler scheduler(kProducerCount, 64);
    scheduler.start(source);

    for (std::uint32_t producer = 0; producer < kProducerCount; ++producer) {
        scheduler.submit([&queue, producer] {
            for (std::uint32_t sequence = 0; sequence < kPerProducer; ++sequence) {
                const std::uint32_t id = (producer * kPerProducer) + sequence;
                while (!queue.publish(makeEvent(Ping{id}))) {
                    std::this_thread::yield();
                }
            }
        });
    }

    // 프레임 경계: 이번 프레임에 제출한 잡이 모두 끝난 뒤에 큐를 비운다.
    scheduler.waitIdle();
    const EventFrameStats stats = queue.consume(dispatcher);

    scheduler.stop();
    scheduler.join();

    CHECK(stats.published == kTotal);
    CHECK(stats.processed == kTotal);
    CHECK(stats.dispatched == kTotal);
    CHECK(stats.unregistered == 0);
    CHECK(stats.invalid == 0);
    CHECK(stats.dropped == 0);
    CHECK(queue.empty());

    for (const std::uint32_t count : seen) {
        CHECK(count == 1);
    }
}
