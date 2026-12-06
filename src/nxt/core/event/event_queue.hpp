#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <nxt/core/concurrency/mpsc_queue.hpp>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event.hpp>
#include <vector>

namespace nxt::core::event {

/**
 * @brief 한 프레임 경계에서 발행하고 처리한 이벤트 수이다.
 */
struct EventFrameStats {
    /// @brief 이번 경계까지 큐에 들어간 이벤트 수이다. publish()가 성공한 수다.
    std::uint64_t published{0};

    /// @brief 이번에 큐에서 꺼낸 이벤트 수이다.
    std::uint64_t processed{0};

    /// @brief 등록된 핸들러가 받은 이벤트 수이다.
    std::uint64_t dispatched{0};

    /// @brief 등록된 핸들러가 없어 거부된 이벤트 수이다.
    std::uint64_t unregistered{0};

    /// @brief 타입 ID가 무효라 거부된 이벤트 수이다.
    std::uint64_t invalid{0};

    /// @brief 큐가 가득 차 publish()가 거부한 이벤트 수이다. 0이어야 유실이 없다.
    std::uint64_t dropped{0};
};

/**
 * @brief 여러 생산자가 넣은 Event를 메인 스레드 하나가 프레임 경계에서 꺼내는 큐이다.
 *
 * 1-C2의 MpscQueue<Event>를 그대로 감싼다. 생산자는 worker 스레드일 수 있고,
 * consume()은 메인 스레드 하나만 부른다. consume()은 큐를 비운 뒤 각 이벤트를
 * Dispatcher로 넘기고, 이번 경계의 발행·처리 수를 돌려준다.
 *
 * 계약:
 * - publish()는 여러 스레드가 동시에 불러도 된다. 큐가 가득 차면 false를 돌려주고
 *   이벤트를 넣지 않는다.
 * - consume()은 메인 스레드 하나만 부른다. 호출 전에 그 프레임의 생산자를 모두
 *   멈춰야 한다. Engine은 Scheduler::waitIdle() 뒤에 부른다.
 * - consume()이 반환하면 이번 경계의 published와 processed가 같다. 다르면
 *   생산자가 아직 돌고 있거나 큐 계약을 어긴 것이다(Debug에서 assert).
 * - 같은 생산자가 publish한 순서는 consume 결과에서 유지된다. 서로 다른 생산자
 *   사이의 순서는 보장하지 않는다.
 * - consume()은 재진입할 수 없다. 핸들러 안에서 consume()을 다시 부르지 않는다.
 *   핸들러는 예외를 던지면 안 된다. 던지면 아직 처리하지 않은 이벤트가 유실된다.
 *
 * @note Thread safety: publish()는 thread-safe하고 consume()은 단일 소비자 전용이다.
 * @note EventQueue의 수명이 생산자·소비자보다 길어야 한다.
 */
class EventQueue final {
public:
    /**
     * @brief 큐를 만든다.
     *
     * @param[in] capacity 저장할 수 있는 최대 이벤트 수. 2 이상의 2의 거듭제곱이다.
     */
    explicit EventQueue(std::size_t capacity);

    EventQueue(const EventQueue&) = delete;
    EventQueue& operator=(const EventQueue&) = delete;
    EventQueue(EventQueue&&) = delete;
    EventQueue& operator=(EventQueue&&) = delete;

    /**
     * @brief 이벤트 하나를 큐에 넣는다.
     *
     * @param[in] event 넣을 이벤트. 성공하면 큐로 복사된다.
     * @return 넣었으면 true, 가득 차서 넣지 못했으면 false.
     */
    [[nodiscard]]
    bool publish(const Event& event) noexcept;

    /**
     * @brief 큐를 비우고 각 이벤트를 Dispatcher로 넘긴다.
     *
     * @param[in] dispatcher 등록된 핸들러를 찾을 표.
     * @return 이번 경계의 발행·처리·거부 수.
     */
    [[nodiscard]]
    EventFrameStats consume(const Dispatcher& dispatcher);

    /**
     * @brief 생산자가 살아 있어도 큐를 비운다.
     *
     * consume()과 같지만 "이번 경계의 발행 수 == 처리 수"를 요구하지 않는다.
     * 완료 이벤트를 계속 내는 worker가 있는 프레임 경계에서 쓴다. 처리 수가
     * 발행 수보다 작을 수 있으며, 남은 이벤트는 다음 호출에서 꺼낸다.
     * 누적 발행 수와 누적 처리 수는 같다.
     *
     * @note 소비자 스레드 하나만 부른다. 생산자와 동시에 불러도 된다.
     */
    [[nodiscard]]
    EventFrameStats consumeAvailable(const Dispatcher& dispatcher);

    /// @brief 저장 가능한 최대 이벤트 수를 반환한다.
    [[nodiscard]]
    std::size_t capacity() const noexcept;

    /// @brief 지금 큐에 쌓인 이벤트 수를 반환한다. 스냅샷이다.
    [[nodiscard]]
    std::size_t size() const noexcept;

    /// @brief 지금 큐가 비어 있는지 반환한다. 스냅샷이다.
    [[nodiscard]]
    bool empty() const noexcept;

private:
    [[nodiscard]]
    EventFrameStats consumeImpl(const Dispatcher& dispatcher, bool requireQuiescent);

    /// @brief 이벤트를 보관하는 MPSC 링 버퍼이다.
    concurrency::MpscQueue<Event> queue_;

    /// @brief consume()이 재사용하는 꺼낸 이벤트 목록이다. 매 프레임 할당을 피한다.
    std::vector<Event> drained_;

    /// @brief 지금까지 publish()가 성공한 누적 수이다. 프레임 델타를 낸다.
    std::atomic<std::uint64_t> published_{0};

    /// @brief 지금까지 publish()가 거부한 누적 수이다.
    std::atomic<std::uint64_t> dropped_{0};

    /// @brief 이전 consume() 시점의 published_ 값이다.
    std::uint64_t consumedPublished_{0};

    /// @brief 이전 consume() 시점의 dropped_ 값이다.
    std::uint64_t consumedDropped_{0};
};

} // namespace nxt::core::event
