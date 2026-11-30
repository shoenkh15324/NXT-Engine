#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace nxt::core::event {

/// @brief 이벤트 종류를 구분하는 ID이다.
using EventTypeId = std::uint32_t;

/// @brief 유효한 이벤트 타입이 아님을 나타내는 값이다.
inline constexpr EventTypeId kInvalidEventTypeId = 0;

/// @brief Event가 담을 수 있는 payload의 최대 바이트 수이다.
inline constexpr std::size_t kMaxEventPayloadSize = 64;

/// @brief Event와 payload 저장소이다. 타입 정보 없이 바이트만 보관한다.
using EventPayload = std::array<std::byte, kMaxEventPayloadSize>;

/**
 * @brief payload로 쓸 수 있는 타입인지 검사한다.
 *
 * 값만 담는 POD여야 하고, 64바이트를 넘으면 안 된다. 큰 데이터는 직접 넣지 않고
 * 핸들로 바꿔 넣는다.
 *
 * @note std::is_trivial 대신 trivially copyable + standard layout + default
 *       constructible을 쓴다. 프로젝트의 payload 구조체는 기본 멤버 초기화를 쓰므로
 *       엄격한 is_trivial 검사를 통과하지 못하지만, 바이트 복사 계약에는 문제가 없다.
 */
template <typename T>
concept EventPayloadType = std::is_trivially_copyable_v<T> && std::is_standard_layout_v<T> &&
                           std::is_default_constructible_v<T> && (sizeof(T) <= kMaxEventPayloadSize);

namespace detail {

/// @brief FNV-1a 32비트 해시의 시작 값이다.
inline constexpr EventTypeId kFnvOffsetBasis = 2166136261u;

/// @brief FNV-1a 32비트 해시의 소수이다.
inline constexpr EventTypeId kFnvPrime = 16777619u;

/**
 * @brief 타입 이름을 32비트 해시로 바꾼다.
 *
 * RTTI와 전역 레지스트리 없이 타입을 구분하려고 컴파일 시 계산한다. 같은 빌드
 * 안에서 같은 타입은 항상 같은 값을, 다른 타입은 (해시 충돌이 없는 한) 다른 값을
 * 가진다.
 */
constexpr EventTypeId hashTypeName(std::string_view name) noexcept {
    EventTypeId hash = kFnvOffsetBasis;
    for (const char character : name) {
        hash ^= static_cast<EventTypeId>(static_cast<unsigned char>(character));
        hash *= kFnvPrime;
    }
    return (hash == kInvalidEventTypeId) ? 1u : hash;
}

/**
 * @brief 타입 T의 이름을 해시해 ID로 만든다.
 *
 * __PRETTY_FUNCTION__/__FUNCSIG__은 T를 포함하므로 인스턴스마다 값이 다르다.
 * 이 문자열은 컴파일러마다 다르지만, 같은 빌드 안에서는 안정적이다.
 */
template <typename T>
constexpr EventTypeId typeIdOf() noexcept {
#if defined(_MSC_VER)
    constexpr std::string_view name = __FUNCSIG__;
#else
    constexpr std::string_view name = __PRETTY_FUNCTION__;
#endif
    return hashTypeName(name);
}

} // namespace detail

/**
 * @brief 타입 T의 이벤트 타입 ID이다.
 *
 * RTTI를 쓰지 않고 컴파일 시 계산한다. Dispatcher는 이 값을 키로 핸들러를 찾는다.
 *
 * @note 32비트 해시이므로 서로 다른 타입이 같은 값으로 충돌할 이론적 가능성이 있다.
 *       현재 정의된 이벤트 타입은 테스트에서 중복이 없는지 확인한다.
 * @note 이 값은 빌드 간에 안정적이지 않다. 직렬화나 네트워크 전송에 쓰지 않는다.
 */
template <typename T>
inline constexpr EventTypeId kEventTypeId = detail::typeIdOf<T>();

/**
 * @brief 큐에 넣고 디스패치할 이벤트 하나이다.
 *
 * 타입 ID와 64바이트 payload 저장소만 가진 값 타입이다. 생성할 때 payload 타입을
 * 정하고, 소비자가 같은 타입으로 꺼낸다.
 *
 * payload에는 값만 넣는다. 문자열·버퍼처럼 수명이 있는 데이터는 payload에 직접
 * 넣지 말고 핸들(예: Handle<Tag>, 요청 ID)만 넣는다. Event는 큐에 복사되므로
 * 포인터가 가리키는 대상의 수명을 Event가 보장하지 않는다.
 *
 * @note trivially copyable이어야 한다. MPSC 큐가 값으로 복사하고, 소비자는
 *       프레임 경계에서 한 번에 꺼낸다.
 * @note Thread safety: 값 타입이므로 복사 자체는 안전하다. payload가 가리키는
 *       핸들의 유효성은 별도 계약이다.
 */
struct Event {
    /// @brief 이벤트 종류를 구분하는 ID이다. 기본값은 무효 ID이다.
    EventTypeId type{kInvalidEventTypeId};

    /// @brief 타입 ID에 맞는 payload 바이트이다. 남는 바이트는 0으로 둔다.
    ///        8바이트 경계에 두어 헤더 8바이트 + payload 64바이트 = 72바이트로 고정한다.
    alignas(8) EventPayload payload{};

    /// @brief 타입 ID가 채워져 있는지 반환한다.
    [[nodiscard]]
    constexpr bool valid() const noexcept {
        return type != kInvalidEventTypeId;
    }
};

static_assert(std::is_trivially_copyable_v<Event>, "Event는 trivially copyable이어야 한다.");
static_assert(std::is_standard_layout_v<Event>, "Event는 standard layout이어야 한다.");
static_assert(sizeof(EventPayload) == kMaxEventPayloadSize, "payload 저장소는 64바이트여야 한다.");
static_assert(offsetof(Event, payload) == 8, "Event 헤더는 8바이트여야 한다.");
static_assert(sizeof(Event) == 72, "Event는 8바이트 헤더와 64바이트 payload로 고정한다.");
static_assert(alignof(Event) == 8, "Event는 8바이트 정렬이어야 한다.");

/**
 * @brief 지정한 타입 ID로 Event를 만든다.
 *
 * 같은 payload 모양을 여러 이벤트 타입이 공유할 때 쓴다.
 *
 * @param[in] type       이벤트 타입 ID.
 * @param[in] payload    담을 값. sizeof(T) 바이트만 복사하고 나머지는 0으로 둔다.
 * @return 타입 ID와 payload가 채워진 Event.
 */
template <EventPayloadType T>
[[nodiscard]]
Event makeEvent(EventTypeId type, const T& payload) noexcept {
    Event event{};
    event.type = type;
    std::memcpy(event.payload.data(), &payload, sizeof(T));
    return event;
}

/**
 * @brief payload 타입 T로 Event를 만든다. 타입 ID는 kEventTypeId<T>이다.
 *
 * @param[in] payload 담을 값. sizeof(T) 바이트만 복사하고 나머지는 0으로 둔다.
 * @return 타입 ID와 payload가 채워진 Event.
 */
template <EventPayloadType T>
[[nodiscard]]
Event makeEvent(const T& payload) noexcept {
    return makeEvent(kEventTypeId<T>, payload);
}

/**
 * @brief Event의 payload를 T로 복사해 꺼낸다.
 *
 * @param[in] event payload를 읽을 Event.
 * @return 복사한 payload 값.
 *
 * @note event.type이 T의 ID와 맞는지는 호출자가 보장한다. Dispatcher는 타입 ID별
 *       핸들러를 등록하므로 핸들러가 자기 payload 타입을 알고 있다.
 */
template <EventPayloadType T>
[[nodiscard]]
T eventPayload(const Event& event) noexcept {
    T payload{};
    std::memcpy(&payload, event.payload.data(), sizeof(T));
    return payload;
}

} // namespace nxt::core::event
