#include <atomic>
#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <numeric>
#include <nxt/core/concurrency/spsc_queue.hpp>
#include <nxt/core/jobs/parallel.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <thread>
#include <vector>

namespace {

namespace concurrency = ::nxt::core::concurrency;
namespace jobs = ::nxt::core::jobs;

/// @brief 반복 회차 수이다. 1-B9의 "스트레스 100회" 조건과 같다.
constexpr std::size_t kRounds = 100;

} // namespace

TEST_CASE("Scheduler는 100회 배치에서 모든 잡을 정확히 한 번 실행한다.") {
    jobs::StdThreadSource source;
    jobs::Scheduler scheduler(4, 64);
    scheduler.start(source);

    for (std::size_t round = 0; round < kRounds; ++round) {
        // 회차마다 잡 수를 바꿔 큐가 가득 차는 재시도 경로와 아닌 경로를 모두 지난다.
        const std::size_t jobCount = 1 + ((round * 37) % 2'000);

        // 2면 중복 실행, 0이면 유실이다. 둘 다 계약 위반이라 원자적으로 센다.
        std::vector<std::atomic<std::uint32_t>> runs(jobCount);
        for (std::atomic<std::uint32_t>& run : runs) {
            run.store(0, std::memory_order_relaxed);
        }

        for (std::size_t index = 0; index < jobCount; ++index) {
            scheduler.submit([&runs, index] { runs[index].fetch_add(1, std::memory_order_relaxed); });
        }
        scheduler.waitIdle();

        std::size_t executed = 0;
        std::size_t missing = 0;
        for (const std::atomic<std::uint32_t>& run : runs) {
            const std::uint32_t count = run.load(std::memory_order_relaxed);
            executed += count;
            if (count == 0) {
                ++missing;
            }
        }

        CAPTURE(round);
        CAPTURE(jobCount);
        REQUIRE(missing == 0);
        CHECK(executed == jobCount);
    }

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("Scheduler는 worker 하나에서 제출 순서대로 잡을 실행한다.") {
    constexpr std::size_t kJobCount = 500;

    jobs::StdThreadSource source;
    jobs::Scheduler scheduler(1, 8);

    // 실행 중에 재할당이 일어나면 worker가 옮겨진 버퍼를 만진다. 미리 확보한다.
    std::vector<std::size_t> order;
    order.reserve(kJobCount);

    scheduler.start(source);
    for (std::size_t index = 0; index < kJobCount; ++index) {
        // 큐 용량이 8이라 제출이 실행을 앞지르면 submit이 재시도 경로를 지난다.
        scheduler.submit([&order, index] { order.push_back(index); });
    }
    scheduler.waitIdle();

    std::vector<std::size_t> expected(kJobCount);
    std::iota(expected.begin(), expected.end(), std::size_t{0});
    CHECK(order == expected);

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("parallelFor는 100회 반복에서 모든 원소를 정확히 한 번 덮는다.") {
    constexpr std::size_t kMaxItems = 5'000;

    jobs::StdThreadSource source;
    jobs::Scheduler scheduler(3, 64);
    scheduler.start(source);

    for (std::size_t round = 0; round < kRounds; ++round) {
        // begin을 0이 아닌 값으로 옮겨 청크 경계가 범위 밖으로 새지 않는지 본다.
        const std::size_t begin = (round * 13) % 97;
        const std::size_t itemCount = 1 + ((round * 37) % kMaxItems);
        const std::size_t end = begin + itemCount;
        const std::size_t chunkCount = jobs::parallelForChunkCount(scheduler.workerCount(), itemCount);

        // 범위 밖 원소도 함께 세어 begin 이전을 건드리지 않는지 확인다.
        std::vector<std::atomic<std::uint32_t>> hits(end);
        for (std::atomic<std::uint32_t>& hit : hits) {
            hit.store(0, std::memory_order_relaxed);
        }

        std::vector<std::atomic<std::uint32_t>> chunks(chunkCount);
        for (std::atomic<std::uint32_t>& chunk : chunks) {
            chunk.store(0, std::memory_order_relaxed);
        }

        const auto visit = [&hits, &chunks](std::size_t chunk, std::size_t chunkBegin, std::size_t chunkEnd) {
            chunks[chunk].fetch_add(1, std::memory_order_relaxed);
            for (std::size_t index = chunkBegin; index < chunkEnd; ++index) {
                hits[index].fetch_add(1, std::memory_order_relaxed);
            }
        };
        jobs::parallelFor(scheduler, begin, end, visit);

        std::size_t wrongHits = 0;
        for (std::size_t index = 0; index < end; ++index) {
            const std::uint32_t expected = (index >= begin) ? 1 : 0;
            if (hits[index].load(std::memory_order_relaxed) != expected) {
                ++wrongHits;
            }
        }

        std::size_t wrongChunks = 0;
        for (const std::atomic<std::uint32_t>& chunk : chunks) {
            if (chunk.load(std::memory_order_relaxed) != 1) {
                ++wrongChunks;
            }
        }

        CAPTURE(round);
        CAPTURE(begin);
        CAPTURE(itemCount);
        REQUIRE(wrongHits == 0);
        REQUIRE(wrongChunks == 0);
    }

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("SpscQueue는 용량 1부터 64까지 실제 스레드에서 유실 없이 순서를 지킨다.") {
    constexpr std::size_t kCount = 10'000;

    for (const std::size_t capacity :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}, std::size_t{8}, std::size_t{64}}) {
        concurrency::SpscQueue<std::size_t> queue(capacity);
        std::vector<std::size_t> received;
        received.reserve(kCount);

        std::thread producer([&queue] {
            for (std::size_t index = 0; index < kCount; ++index) {
                while (!queue.try_push(std::size_t{index})) {
                    std::this_thread::yield();
                }
            }
        });

        std::thread consumer([&queue, &received] {
            std::size_t value = 0;
            while (received.size() < kCount) {
                if (queue.try_pop(value)) {
                    received.push_back(value);
                } else {
                    std::this_thread::yield();
                }
            }
        });

        producer.join();
        consumer.join();

        std::vector<std::size_t> expected(kCount);
        std::iota(expected.begin(), expected.end(), std::size_t{0});
        CAPTURE(capacity);
        CHECK(received == expected);
    }
}
