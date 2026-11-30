#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <nxt/core/diagnostics/assert.hpp>
#include <type_traits>
#include <utility>
#include <vector>

namespace nxt::core::concurrency {

/**
 * @brief 여러 생산자와 소비자 하나가 공유하는 고정 용량 lock-free 큐이다.
 *
 * Dmitry Vyukov의 bounded MPMC 링 버퍼를 단일 소비자 계약으로 사용한다. 각 셀은
 * 시퀀스 번호로 "쓸 수 있음 / 발행됨 / 비울 수 있음"을 구분하고, 생산자는 CAS로
 * 위치를 예약한 뒤 시퀀스 store로 데이터를 공개한다. mutex를 쓰지 않는다.
 *
 * 계약:
 * - capacity는 2 이상의 2의 거듭제곱이어야 한다. 링 인덱스는 `position & (capacity - 1)`이다.
 * - push()는 여러 생산자 스레드가 동시에 불러도 된다. 큐가 가득 차면 false를
 *   돌려주고 원소를 넣지 않는다.
 * - drain()은 소비자 스레드 하나만 부른다. 지금 꺼낼 수 있는 원소를 모두 꺼낸다.
 * - 같은 생산자가 push한 순서는 drain 결과에서 유지된다. 서로 다른 생산자 사이의
 *   순서는 보장하지 않는다.
 * - push()와 drain()은 동시에 실행될 수 있다.
 *
 * @note T는 기본 생성, 이동 생성, 예외를 던지지 않는 move 대입이 가능해야 한다.
 *       셀을 미리 만들어 두고 push가 셀에 대입하기 때문이다.
 * @note 소비자가 아직 발행되지 않은 셀을 만나면 그 자리에서 drain을 끝낸다.
 *       생산자가 위치를 예약한 뒤 deschedule되면 그 원소는 다음 drain에서 꺼낸다.
 * @note Queue의 수명이 생산자·소비자보다 길어야 한다. 파괴 중 push/drain은 계약 위반이다.
 */
template <typename T>
class MpscQueue final {
public:
    static_assert(std::atomic<std::size_t>::is_always_lock_free, "MpscQueue 인덱스는 lock-free atomic이어야 한다.");
    static_assert(std::is_default_constructible_v<T>, "MpscQueue는 기본 생성 가능한 T만 지원한다.");
    static_assert(std::is_move_constructible_v<T>, "MpscQueue는 이동 생성 가능한 T만 지원한다.");
    static_assert(std::is_nothrow_move_assignable_v<T>, "MpscQueue는 예외를 던지지 않는 move 대입만 지원한다.");

    /**
     * @brief 큐를 만든다.
     *
     * @param[in] capacity 저장할 수 있는 최대 원소 수. 2 이상의 2의 거듭제곱이어야 한다.
     */
    explicit MpscQueue(std::size_t capacity)
        : capacity_(checkedCapacity(capacity)), mask_(capacity_ - 1), buffer_(std::make_unique<Cell[]>(capacity_)) {
        for (std::size_t index = 0; index < capacity_; ++index) {
            buffer_[index].sequence.store(index, std::memory_order_relaxed);
        }
    }

    MpscQueue(const MpscQueue&) = delete;
    MpscQueue& operator=(const MpscQueue&) = delete;
    MpscQueue(MpscQueue&&) = delete;
    MpscQueue& operator=(MpscQueue&&) = delete;

    /**
     * @brief 원소 하나를 복사로 넣는다.
     *
     * @param[in] value 넣을 원소. 성공하면 큐로 복사된다.
     * @return 넣었으면 true, 가득 차서 넣지 못했으면 false.
     */
    [[nodiscard]]
    bool push(const T& value) noexcept {
        static_assert(std::is_nothrow_move_assignable_v<T>,
                      "MpscQueue::push(const T&)는 예외를 던지지 않는 copy 대입이 필요하다.");
        return pushValue(value);
    }

    /**
     * @brief 원소 하나를 move로 넣는다.
     *
     * @param[in] value 넣을 원소. 성공하면 큐로 move된다.
     * @return 넣었으면 true, 가득 차서 넣지 못했으면 false.
     *
     * @note false를 돌려줄 때 value는 move되지 않는다. 호출자가 재시도할 수 있다.
     */
    [[nodiscard]]
    bool push(T&& value) noexcept {
        return pushValue(std::move(value));
    }

    /**
     * @brief 지금 꺼낼 수 있는 원소를 모두 꺼내 out 뒤에 이어 붙인다.
     *
     * @param[out] out 꺼낸 원소를 이어 붙일 벡터. 기존 원소는 유지된다.
     * @return 이번에 꺼낸 원소 수. 큐가 비어 있으면 0이고 out은 바뀌지 않는다.
     *
     * @note 소비자 스레드 하나만 부른다. drain 중 들어온 push는 다음 drain에서 꺼낸다.
     */
    [[nodiscard]]
    std::size_t drain(std::vector<T>& out) {
        std::size_t count = 0;
        T value{};
        while (tryPop(value)) {
            out.push_back(std::move(value));
            ++count;
        }
        return count;
    }

    /// @brief 저장 가능한 최대 원소 수를 반환한다.
    [[nodiscard]]
    std::size_t capacity() const noexcept {
        return capacity_;
    }

    /**
     * @brief 지금 큐가 비어 있는지 반환한다. 스냅샷이며 동시에 바뀔 수 있다.
     *
     * @note 생산자가 위치를 예약하고 아직 발행하지 않은 동안에도 true일 수 있다.
     *       종료 판단에는 생산자 종료를 함께 확인한다.
     */
    [[nodiscard]]
    bool empty() const noexcept {
        return size() == 0;
    }

    /**
     * @brief 지금 큐에 쌓인 원소 수를 반환한다. 스냅샷이며 대기 판단에 쓰지 않는다.
     *
     * @note 예약만 하고 아직 발행하지 않은 슬롯도 포함할 수 있어 실제 drain 수보다 크다.
     */
    [[nodiscard]]
    std::size_t size() const noexcept {
        const std::size_t enqueue = enqueuePosition_.load(std::memory_order_acquire);
        const std::size_t dequeue = dequeuePosition_.load(std::memory_order_acquire);
        return (enqueue > dequeue) ? (enqueue - dequeue) : 0;
    }

private:
    /// @brief 링 버퍼의 한 칸이다. sequence가 value의 공개 시점을 정한다.
    struct Cell {
        /// @brief 이 셀의 상태 번호이다. 생산자와 소비자가 acquire/release로 맞춘다.
        std::atomic<std::size_t> sequence{0};

        /// @brief 생산자가 쓰고 소비자가 읽는 값이다. sequence가 데이터를 동기화한다.
        T value{};
    };

    /// @brief capacity가 2 이상의 2의 거듭제곱인지 검증한다.
    [[nodiscard]]
    static std::size_t checkedCapacity(std::size_t capacity) noexcept {
        NXT_ASSERT_MSG(capacity >= 2, "MpscQueue의 capacity는 2 이상이어야 한다.");
        NXT_ASSERT_MSG((capacity & (capacity - 1)) == 0, "MpscQueue의 capacity는 2의 거듭제곱이어야 한다.");
        return capacity;
    }

    /// @brief 값을 큐에 넣는 공통 경로이다. 위치를 예약한 뒤에만 value를 대입한다.
    template <typename U>
    [[nodiscard]]
    bool pushValue(U&& value) noexcept {
        std::size_t position = enqueuePosition_.load(std::memory_order_relaxed);
        for (;;) {
            Cell& cell = buffer_[position & mask_];
            const std::size_t sequence = cell.sequence.load(std::memory_order_acquire);
            const std::ptrdiff_t difference =
                static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position);
            if (difference == 0) {
                if (enqueuePosition_.compare_exchange_weak(position, position + 1, std::memory_order_relaxed,
                                                           std::memory_order_relaxed)) {
                    cell.value = std::forward<U>(value);
                    // 위치 예약과 값 쓰기가 끝났음을 소비자에게 공개한다.
                    cell.sequence.store(position + 1, std::memory_order_release);
                    return true;
                }
            } else if (difference < 0) {
                return false;
            } else {
                position = enqueuePosition_.load(std::memory_order_relaxed);
            }
        }
    }

    /// @brief 원소 하나를 꺼낸다. drain 전용이며 소비자 한 스레드만 부른다.
    [[nodiscard]]
    bool tryPop(T& out) noexcept {
        std::size_t position = dequeuePosition_.load(std::memory_order_relaxed);
        for (;;) {
            Cell& cell = buffer_[position & mask_];
            const std::size_t sequence = cell.sequence.load(std::memory_order_acquire);
            const std::ptrdiff_t difference =
                static_cast<std::ptrdiff_t>(sequence) - static_cast<std::ptrdiff_t>(position + 1);
            if (difference == 0) {
                if (dequeuePosition_.compare_exchange_weak(position, position + 1, std::memory_order_relaxed,
                                                           std::memory_order_relaxed)) {
                    out = std::move(cell.value);
                    // 슬롯을 다 읽었다는 사실을 생산자에게 공개한다.
                    cell.sequence.store(position + capacity_, std::memory_order_release);
                    return true;
                }
            } else if (difference < 0) {
                return false;
            } else {
                position = dequeuePosition_.load(std::memory_order_relaxed);
            }
        }
    }

    /// @brief 저장 가능한 최대 원소 수이다. 2 이상의 2의 거듭제곱이다.
    std::size_t capacity_;

    /// @brief capacity - 1이다. 링 인덱스를 비트 AND로 구한다.
    std::size_t mask_;

    /// @brief capacity개의 셀을 가진 링 버퍼이다.
    std::unique_ptr<Cell[]> buffer_;

    /// @brief 생산자가 다음에 예약할 위치이다. 소비자와 캐시 라인을 분리한다.
    alignas(64) std::atomic<std::size_t> enqueuePosition_{0};

    /// @brief 소비자가 다음에 읽을 위치이다. 생산자와 캐시 라인을 분리한다.
    alignas(64) std::atomic<std::size_t> dequeuePosition_{0};
};

} // namespace nxt::core::concurrency
