#include <nxt/core/event/dispatcher.hpp>
#include <utility>

namespace nxt::core::event {

bool Dispatcher::addHandler(EventTypeId type, EventHandler handler) {
    if ((type == kInvalidEventTypeId) || !handler) {
        return false;
    }

    // emplace는 같은 키가 있으면 새 값을 버리고 기존 값을 유지한다. 그래서 중복
    // 등록이 기존 핸들러를 조용히 덮어쓰지 않는다.
    return handlers_.emplace(type, std::move(handler)).second;
}

DispatchResult Dispatcher::dispatch(const Event& event) const noexcept {
    if (!event.valid()) {
        return DispatchResult::InvalidEvent;
    }

    const auto found = handlers_.find(event.type);
    if (found == handlers_.end()) {
        return DispatchResult::Unregistered;
    }

    found->second(event);
    return DispatchResult::Dispatched;
}

bool Dispatcher::hasHandler(EventTypeId type) const noexcept {
    return (type != kInvalidEventTypeId) && (handlers_.find(type) != handlers_.end());
}

std::size_t Dispatcher::handlerCount() const noexcept {
    return handlers_.size();
}

} // namespace nxt::core::event
