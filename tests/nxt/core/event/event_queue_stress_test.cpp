#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event_queue.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <thread>
#include <vector>

namespace {

using nxt::core::event::Dispatcher;
using nxt::core::event::EventFrameStats;
using nxt::core::event::EventQueue;
using nxt::core::event::makeEvent;
using nxt::core::jobs::Scheduler;
using nxt::core::jobs::StdThreadSource;

struct Ping {
    std::uint32_t id{0};
};

} // namespace

TEST_CASE("EventQueue는 반복 프레임 경계에서 유실·중복 없이 디스패치한다.") {
    constexpr std::uint32_t kRounds = 20;
    constexpr std::uint32_t kProducerCount = 4;
    constexpr std::uint32_t kPerProducer = 2000;
    constexpr std::size_t kTotal = kProducerCount * kPerProducer;
    constexpr std::size_t kCapacity = 8192;

    EventQueue queue(kCapacity);
    Dispatcher dispatcher;
    std::vector<std::uint32_t> seen(kTotal, 0);

    REQUIRE(dispatcher.addHandler<Ping>([&seen](const Ping& ping) { ++seen[ping.id]; }));

    StdThreadSource source;
    Scheduler scheduler(kProducerCount, 64);
    scheduler.start(source);

    for (std::uint32_t round = 0; round < kRounds; ++round) {
        std::fill(seen.begin(), seen.end(), 0);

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

        // 프레임 경계: worker가 모두 멈춘 뒤 큐를 비운다.
        scheduler.waitIdle();
        const EventFrameStats stats = queue.consume(dispatcher);

        REQUIRE(stats.published == kTotal);
        REQUIRE(stats.processed == kTotal);
        REQUIRE(stats.dispatched == kTotal);
        REQUIRE(stats.unregistered == 0);
        REQUIRE(stats.invalid == 0);
        REQUIRE(stats.dropped == 0);

        for (const std::uint32_t count : seen) {
            REQUIRE(count == 1);
        }
    }

    scheduler.stop();
    scheduler.join();
}
