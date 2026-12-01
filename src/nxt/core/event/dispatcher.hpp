#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <nxt/core/event/event.hpp>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace nxt::core::event {

/// @brief 등록된 이벤트 핸들러의 타입이다. Event를 받아 payload를 직접 해석한다.
using EventHandler = std::function<void(const Event&)>;

/// @brief dispatch()의 결과이다.
enum class DispatchResult : std::uint8_t {
    /// @brief 등록된 핸들러를 한 번 호출했다.
    Dispatched = 0,

    /// @brief 유효한 타입 ID지만 등록된 핸들러가 없다.
    Unregistered,

    /// @brief 이벤트의 타입 ID가 무효다.
    InvalidEvent,
};

/**
 * @brief 타입 ID별 핸들러를 등록하고 이벤트를 한 번씩 호출한다.
 *
 * 계약:
 * - addHandler()는 dispatch()를 시작하기 전에만 부른다. 등록과 디스패치를 동시에
 *   하지 않는다.
 * - 같은 타입 ID를 두 번 등록하면 두 번째 등록은 거부되고 기존 핸들러가 유지된다.
 * - dispatch()는 이벤트마다 핸들러를 정확히 한 번 부른다. 미등록 타입은
 *   Unregistered, 무효 타입은 InvalidEvent로 돌려주고 핸들러를 부르지 않는다.
 * - 핸들러는 예외를 던지면 안 된다.
 *
 * @note Thread safety: thread-safe하지 않다. 등록과 dispatch는 같은 스레드에서
 *       하거나, dispatch를 시작하기 전에 등록을 끝내야 한다.
 */
class Dispatcher final {
public:
    Dispatcher() = default;
    ~Dispatcher() = default;

    Dispatcher(const Dispatcher&) = delete;
    Dispatcher& operator=(const Dispatcher&) = delete;
    Dispatcher(Dispatcher&&) = delete;
    Dispatcher& operator=(Dispatcher&&) = delete;

    /**
     * @brief 타입 ID에 핸들러를 등록한다.
     *
     * @param[in] type    이벤트 타입 ID. kInvalidEventTypeId이면 안 된다.
     * @param[in] handler 호출할 핸들러. 비어 있으면 안 된다.
     * @return 등록했으면 true. 무효 ID, 빈 핸들러, 이미 등록된 ID면 false.
     */
    bool addHandler(EventTypeId type, EventHandler handler);

    /**
     * @brief payload 타입 T의 ID로 핸들러를 등록한다.
     *
     * @param[in] handler T를 받는 호출 가능 객체. Dispatcher가 Event에서 payload를
     *                    꺼내 넘긴다.
     * @return 등록했으면 true. 이미 등록된 ID면 false.
     *
     * @note handler는 복사 가능해야 한다. std::function에 저장되기 때문이다.
     */
    template <EventPayloadType T, typename F>
    bool addHandler(F&& handler) {
        static_assert(std::is_invocable_v<F&, T>, "핸들러는 T를 받아 호출 가능해야 한다.");
        static_assert(std::is_copy_constructible_v<std::decay_t<F>>,
                      "핸들러는 std::function에 저장되므로 복사 가능해야 한다.");
        return addHandler(kEventTypeId<T>, [function = std::forward<F>(handler)](const Event& event) mutable {
            function(eventPayload<T>(event));
        });
    }

    /**
     * @brief 이벤트를 타입 ID에 맞는 핸들러로 한 번 디스패치한다.
     *
     * @param[in] event 디스패치할 이벤트.
     * @return 등록된 타입이면 Dispatched, 미등록이면 Unregistered, 무효 타입이면
     *         InvalidEvent.
     */
    [[nodiscard]]
    DispatchResult dispatch(const Event& event) const noexcept;

    /// @brief type에 핸들러가 등록되어 있는지 반환한다.
    [[nodiscard]]
    bool hasHandler(EventTypeId type) const noexcept;

    /// @brief 등록된 핸들러 수를 반환한다.
    [[nodiscard]]
    std::size_t handlerCount() const noexcept;

private:
    /// @brief 타입 ID에서 핸들러로 가는 표이다.
    std::unordered_map<EventTypeId, EventHandler> handlers_;
};

} // namespace nxt::core::event
