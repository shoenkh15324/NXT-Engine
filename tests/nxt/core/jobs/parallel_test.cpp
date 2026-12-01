#include <algorithm>
#include <atomic>
#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/core/jobs/parallel.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <nxt/core/jobs/std_thread_source.hpp>
#include <vector>

namespace {

using nxt::core::jobs::kChunksPerWorker;
using nxt::core::jobs::parallelFor;
using nxt::core::jobs::parallelForChunkCount;
using nxt::core::jobs::Scheduler;
using nxt::core::jobs::StdThreadSource;

// parallelFor는 내부에서 waitIdle()을 부르므로 FakeThreadSource로는 결정적 실행을
// 만들 수 없다. body를 꺼내기 전에 waitIdle()이 이미 멈추기 때문이다. 결정적 계약
// 검증은 Worker와 Scheduler에서 하고, parallelFor는 실제 스레드로 반복 검증한다(1-B9).

} // namespace

TEST_CASE("parallelForChunkCount는 workers x 4와 원소 수 중 작은 값을 쓴다.") {
    static_assert(parallelForChunkCount(4, 1000) == 16);
    static_assert(parallelForChunkCount(4, 5) == 5);

    CHECK(parallelForChunkCount(4, 0) == 0);
    CHECK(parallelForChunkCount(0, 10) == kChunksPerWorker);
}

TEST_CASE("parallelFor는 순차 실행과 같은 결과를 만든다.") {
    constexpr std::size_t kCount = 10'000;

    StdThreadSource source;
    Scheduler scheduler(2, 64);
    std::vector<std::size_t> values(kCount, 0);
    std::vector<std::size_t> begins(parallelForChunkCount(scheduler.workerCount(), kCount), 0);
    std::atomic<std::size_t> calls{0};

    scheduler.start(source);

    parallelFor(scheduler, 0, kCount,
                [&values, &begins, &calls](std::size_t chunk, std::size_t begin, std::size_t end) {
                    calls.fetch_add(1, std::memory_order_relaxed);
                    begins[chunk] = begin;

                    for (std::size_t i = begin; i < end; ++i) {
                        values[i] = i * 3;
                    }
                });

    std::vector<std::size_t> expected(kCount);
    for (std::size_t i = 0; i < kCount; ++i) {
        expected[i] = i * 3;
    }

    CHECK(values == expected);
    CHECK(calls.load(std::memory_order_relaxed) == begins.size());
    CHECK(std::is_sorted(begins.begin(), begins.end()));
    CHECK(begins.front() == 0);

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("parallelFor는 worker 하나에 청크를 4개까지만 만든다.") {
    StdThreadSource source;
    Scheduler scheduler(1, 64);
    std::atomic<std::size_t> chunks{0};
    std::atomic<std::size_t> covered{0};

    scheduler.start(source);

    parallelFor(scheduler, 0, 1000, [&chunks, &covered](std::size_t, std::size_t begin, std::size_t end) {
        chunks.fetch_add(1, std::memory_order_relaxed);
        covered.fetch_add(end - begin, std::memory_order_relaxed);
    });

    CHECK(chunks.load(std::memory_order_relaxed) == kChunksPerWorker);
    CHECK(covered.load(std::memory_order_relaxed) == 1000);

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("parallelFor는 원소 수보다 많은 청크를 만들지 않는다.") {
    StdThreadSource source;
    Scheduler scheduler(2, 32);
    std::vector<std::atomic<int>> indexMarks(3);
    std::vector<std::atomic<int>> chunkMarks(3);

    for (std::atomic<int>& mark : indexMarks) {
        mark.store(0);
    }
    for (std::atomic<int>& mark : chunkMarks) {
        mark.store(0);
    }

    scheduler.start(source);

    parallelFor(scheduler, 0, 3, [&indexMarks, &chunkMarks](std::size_t chunk, std::size_t begin, std::size_t end) {
        chunkMarks[chunk].fetch_add(1, std::memory_order_relaxed);

        for (std::size_t i = begin; i < end; ++i) {
            indexMarks[i].fetch_add(1, std::memory_order_relaxed);
        }
    });

    for (std::size_t i = 0; i < indexMarks.size(); ++i) {
        CHECK(indexMarks[i].load() == 1);
        CHECK(chunkMarks[i].load() == 1);
    }

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("parallelFor는 begin과 end 사이만 실행한다.") {
    StdThreadSource source;
    Scheduler scheduler(2, 32);
    std::vector<int> values(20, -1);

    scheduler.start(source);

    parallelFor(scheduler, 5, 15, [&values](std::size_t, std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            values[i] = static_cast<int>(i);
        }
    });

    for (std::size_t i = 0; i < values.size(); ++i) {
        const bool inside = (i >= 5) && (i < 15);
        CHECK(values[i] == (inside ? static_cast<int>(i) : -1));
    }

    scheduler.stop();
    scheduler.join();
}

TEST_CASE("parallelFor는 빈 범위에서 아무것도 제출하지 않는다.") {
    StdThreadSource source;
    Scheduler scheduler(2, 8);
    std::atomic<int> calls{0};

    scheduler.start(source);

    parallelFor(scheduler, 5, 5, [&calls](std::size_t, std::size_t, std::size_t) { calls.fetch_add(1); });

    CHECK(calls.load() == 0);
    scheduler.waitIdle();

    scheduler.stop();
    scheduler.join();
}
