#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/event/event_queue.hpp>

namespace nxt::core::event {

EventQueue::EventQueue(std::size_t capacity) : queue_(capacity) {
    // consume()이 매 프레임 push_back으로 재할당하지 않도록 미리 잡아 둔다.
    // 큐 용량을 넘는 이벤트는 drain되지 않으므로 이 크기면 충분하다.
    drained_.reserve(capacity);
}

bool EventQueue::publish(const Event& event) noexcept {
    if (!queue_.push(event)) {
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    published_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

EventFrameStats EventQueue::consume(const Dispatcher& dispatcher) {
    return consumeImpl(dispatcher, true);
}

EventFrameStats EventQueue::consumeAvailable(const Dispatcher& dispatcher) {
    return consumeImpl(dispatcher, false);
}

EventFrameStats EventQueue::consumeImpl(const Dispatcher& dispatcher, bool requireQuiescent) {
    EventFrameStats stats;

    // 큐를 먼저 비운 뒤 발행 수를 읽는다. 호출자가 생산자를 멈춘 뒤 부르므로
    // 이번 경계의 성공한 publish 수와 drain 수가 같아야 한다.
    stats.processed = queue_.drain(drained_);

    const std::uint64_t published = published_.load(std::memory_order_relaxed);
    stats.published = published - consumedPublished_;
    consumedPublished_ = published;

    const std::uint64_t dropped = dropped_.load(std::memory_order_relaxed);
    stats.dropped = dropped - consumedDropped_;
    consumedDropped_ = dropped;

    if (requireQuiescent) {
        NXT_ASSERT_MSG(stats.processed == stats.published,
                       "이벤트 큐의 발행 수와 처리 수가 다르다. 생산자가 아직 돌고 있는지 확인한다.");
    }

    for (const Event& event : drained_) {
        switch (dispatcher.dispatch(event)) {
            case DispatchResult::Dispatched:
                ++stats.dispatched;
                break;
            case DispatchResult::Unregistered:
                ++stats.unregistered;
                break;
            case DispatchResult::InvalidEvent:
                ++stats.invalid;
                break;
        }
    }

    drained_.clear();
    return stats;
}

std::size_t EventQueue::capacity() const noexcept {
    return queue_.capacity();
}

std::size_t EventQueue::size() const noexcept {
    return queue_.size();
}

bool EventQueue::empty() const noexcept {
    return queue_.empty();
}

} // namespace nxt::core::event
