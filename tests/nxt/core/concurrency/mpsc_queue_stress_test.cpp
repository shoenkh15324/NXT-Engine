#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/core/concurrency/mpsc_queue.hpp>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using nxt::core::concurrency::MpscQueue;

/**
 * @brief move 여부를 관찰하는 테스트 전용 타입이다.
 *
 * 가득 찬 큐에 push가 실패했을 때 인자가 move되지 않는지 확인한다.
 */
class MoveTracker final {
public:
    MoveTracker() = default;
    explicit MoveTracker(int value) noexcept : value_(value) {}

    MoveTracker(const MoveTracker&) = delete;
    MoveTracker& operator=(const MoveTracker&) = delete;

    MoveTracker(MoveTracker&& other) noexcept : value_(other.value_) {
        other.movedFrom_ = true;
    }

    MoveTracker& operator=(MoveTracker&& other) noexcept {
        value_ = other.value_;
        movedFrom_ = false;
        other.movedFrom_ = true;
        return *this;
    }

    [[nodiscard]]
    int value() const noexcept {
        return value_;
    }

    [[nodiscard]]
    bool movedFrom() const noexcept {
        return movedFrom_;
    }

private:
    int value_{0};
    bool movedFrom_{false};
};

struct Message {
    std::uint32_t producer{0};
    std::uint32_t sequence{0};
    std::array<std::uint64_t, 8> payload{};
};

/**
 * @brief 생산자별 sequence가 0부터 perProducer - 1까지 순서대로 나왔는지 검사한다.
 */
void checkPerProducerOrder(const std::vector<Message>& messages, std::uint32_t producerCount,
                           std::uint32_t perProducer) {
    std::vector<std::uint32_t> expected(producerCount, 0);
    bool ordered = true;
    for (const Message& message : messages) {
        if (message.producer >= producerCount || message.sequence != expected[message.producer]) {
            ordered = false;
            break;
        }
        ++expected[message.producer];
    }

    REQUIRE(ordered);
    for (const std::uint32_t count : expected) {
        CHECK(count == perProducer);
    }
}

} // namespace

TEST_CASE("MpscQueue는 복사하거나 이동할 수 없다.") {
    static_assert(!std::is_copy_constructible_v<MpscQueue<int>>);
    static_assert(!std::is_copy_assignable_v<MpscQueue<int>>);
    static_assert(!std::is_move_constructible_v<MpscQueue<int>>);
    static_assert(!std::is_move_assignable_v<MpscQueue<int>>);
}

TEST_CASE("MpscQueue는 capacity를 보존하고 처음에는 비어 있다.") {
    MpscQueue<int> queue(8);

    CHECK(queue.capacity() == 8);
    CHECK(queue.empty());
    CHECK(queue.size() == 0);
}

TEST_CASE("MpscQueue는 push한 순서대로 drain한다.") {
    MpscQueue<int> queue(4);

    CHECK(queue.push(1));
    CHECK(queue.push(2));
    CHECK(queue.push(3));

    CHECK(queue.size() == 3);
    CHECK_FALSE(queue.empty());

    std::vector<int> out;
    CHECK(queue.drain(out) == 3);
    CHECK(out == std::vector<int>{1, 2, 3});
    CHECK(queue.empty());
    CHECK(queue.size() == 0);
}

TEST_CASE("drain은 기존 결과 뒤에 이어 붙인다.") {
    MpscQueue<int> queue(4);
    std::vector<int> out{99};

    CHECK(queue.push(1));
    CHECK(queue.push(2));

    CHECK(queue.drain(out) == 2);
    CHECK(out == std::vector<int>{99, 1, 2});
}

TEST_CASE("빈 큐의 drain은 out을 바꾸지 않는다.") {
    MpscQueue<int> queue(4);
    std::vector<int> out{7};

    CHECK(queue.drain(out) == 0);
    CHECK(out == std::vector<int>{7});
    CHECK(queue.empty());
}

TEST_CASE("MpscQueue는 가득 차면 push를 거부하고, 비우면 다시 받는다.") {
    MpscQueue<int> queue(4);

    CHECK(queue.push(1));
    CHECK(queue.push(2));
    CHECK(queue.push(3));
    CHECK(queue.push(4));
    CHECK_FALSE(queue.push(5));

    std::vector<int> out;
    REQUIRE(queue.drain(out) == 4);
    CHECK(out == std::vector<int>{1, 2, 3, 4});

    // 링이 감긴 뒤에도 다시 push할 수 있고 순서가 유지된다.
    CHECK(queue.push(5));
    out.clear();
    REQUIRE(queue.drain(out) == 1);
    CHECK(out == std::vector<int>{5});
}

TEST_CASE("MpscQueue는 최소 용량 2에서도 full과 empty를 구분한다.") {
    MpscQueue<int> queue(2);

    CHECK(queue.push(1));
    CHECK(queue.push(2));
    CHECK_FALSE(queue.push(3));
    CHECK(queue.size() == 2);
    CHECK_FALSE(queue.empty());

    std::vector<int> out;
    REQUIRE(queue.drain(out) == 2);
    CHECK(out == std::vector<int>{1, 2});
    CHECK(queue.empty());
    CHECK(queue.size() == 0);
}

TEST_CASE("가득 찬 push 실패는 인자를 move하지 않는다.") {
    MpscQueue<MoveTracker> queue(2);
    CHECK(queue.push(MoveTracker{1}));
    CHECK(queue.push(MoveTracker{2}));

    MoveTracker extra{3};
    CHECK_FALSE(queue.push(std::move(extra)));
    CHECK_FALSE(extra.movedFrom());
    CHECK(extra.value() == 3);

    std::vector<MoveTracker> out;
    REQUIRE(queue.drain(out) == 2);
    REQUIRE(out.size() == 2);
    CHECK(out[0].value() == 1);
    CHECK(out[1].value() == 2);
}

TEST_CASE("MpscQueue는 N 생산자/1 소비자에서 유실·중복·생산자별 순서 역전이 없다.") {
    constexpr std::uint32_t kProducerCount = 4;
    constexpr std::uint32_t kPerProducer = 25'000;
    constexpr std::size_t kTotal = kProducerCount * kPerProducer;
    constexpr std::size_t kCapacity = 1024;

    MpscQueue<Message> queue(kCapacity);
    std::vector<Message> received;
    received.reserve(kTotal);

    std::atomic<bool> producersDone{false};

    std::thread consumer([&queue, &received, &producersDone] {
        while (received.size() < kTotal) {
            if (queue.drain(received) == 0) {
                // 생산자가 모두 끝났고 큐도 비었으면 더 나올 원소가 없다.
                if (producersDone.load(std::memory_order_acquire) && queue.empty()) {
                    break;
                }
                std::this_thread::yield();
            }
        }
    });

    std::vector<std::thread> producers;
    producers.reserve(kProducerCount);
    for (std::uint32_t producer = 0; producer < kProducerCount; ++producer) {
        producers.emplace_back([&queue, producer] {
            for (std::uint32_t sequence = 0; sequence < kPerProducer; ++sequence) {
                Message message{producer, sequence, {}};
                while (!queue.push(std::move(message))) {
                    std::this_thread::yield();
                }
            }
        });
    }

    for (std::thread& producer : producers) {
        producer.join();
    }
    producersDone.store(true, std::memory_order_release);
    consumer.join();

    REQUIRE(received.size() == kTotal);
    checkPerProducerOrder(received, kProducerCount, kPerProducer);
    CHECK(queue.empty());
}
