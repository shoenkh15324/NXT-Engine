#include <array>
#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/core/event/event.hpp>
#include <type_traits>

namespace {

using nxt::core::event::Event;
using nxt::core::event::EventPayload;
using nxt::core::event::eventPayload;
using nxt::core::event::EventPayloadType;
using nxt::core::event::EventTypeId;
using nxt::core::event::kEventTypeId;
using nxt::core::event::kInvalidEventTypeId;
using nxt::core::event::kMaxEventPayloadSize;
using nxt::core::event::makeEvent;

struct MoveRequest {
    std::uint32_t entity{0};
    float dx{0.0f};
    float dy{0.0f};
};

struct MoveResult {
    std::uint32_t entity{0};
    std::int32_t code{0};
};

struct Shutdown {};

struct FullPayload {
    std::array<std::byte, kMaxEventPayloadSize> bytes{};
};

struct TooLargePayload {
    std::array<std::byte, kMaxEventPayloadSize + 1> bytes{};
};

using MoveRequestAlias = MoveRequest;

static_assert(std::is_trivially_copyable_v<Event>);
static_assert(std::is_standard_layout_v<Event>);
static_assert(std::is_trivially_copy_assignable_v<Event>);
static_assert(sizeof(EventPayload) == kMaxEventPayloadSize);
static_assert(sizeof(Event) == 72);
static_assert(alignof(Event) == 8);

static_assert(EventPayloadType<MoveRequest>);
static_assert(EventPayloadType<FullPayload>);
static_assert(!EventPayloadType<TooLargePayload>);

// 정의한 타입들의 ID가 서로 겹치지 않는다.
static_assert(kEventTypeId<MoveRequest> != kInvalidEventTypeId);
static_assert(kEventTypeId<MoveRequest> != kEventTypeId<MoveResult>);
static_assert(kEventTypeId<MoveRequest> != kEventTypeId<Shutdown>);
static_assert(kEventTypeId<MoveResult> != kEventTypeId<Shutdown>);
static_assert(kEventTypeId<FullPayload> != kEventTypeId<MoveRequest>);

// 같은 타입의 별칭은 같은 ID를 가진다.
static_assert(kEventTypeId<MoveRequestAlias> == kEventTypeId<MoveRequest>);

} // namespace

TEST_CASE("Event는 기본값이 무효 타입이고 payload가 0으로 채워진다") {
    const Event event{};

    CHECK_FALSE(event.valid());
    CHECK(event.type == kInvalidEventTypeId);
    CHECK(event.payload == EventPayload{});
}

TEST_CASE("makeEvent는 payload 타입의 ID와 값을 담는다") {
    const MoveRequest request{7, 1.5f, -2.0f};
    const Event event = makeEvent(request);

    CHECK(event.valid());
    CHECK(event.type == kEventTypeId<MoveRequest>);

    const MoveRequest decoded = eventPayload<MoveRequest>(event);
    CHECK(decoded.entity == 7);
    CHECK(decoded.dx == doctest::Approx(1.5f));
    CHECK(decoded.dy == doctest::Approx(-2.0f));
}

TEST_CASE("makeEvent는 명시한 타입 ID를 그대로 쓴다") {
    constexpr EventTypeId kCustomType = 1234;
    const Event event = makeEvent(kCustomType, MoveResult{3, -1});

    CHECK(event.type == kCustomType);
    CHECK(eventPayload<MoveResult>(event).entity == 3);
    CHECK(eventPayload<MoveResult>(event).code == -1);
}

TEST_CASE("Event는 값으로 복사해도 타입과 payload가 유지된다") {
    const Event original = makeEvent(MoveResult{3, -1});
    Event copy = original;

    CHECK(copy.type == original.type);
    CHECK(copy.payload == original.payload);
    CHECK(eventPayload<MoveResult>(copy).code == -1);
}

TEST_CASE("64바이트 payload도 잘리지 않는다") {
    FullPayload payload{};
    for (std::size_t i = 0; i < kMaxEventPayloadSize; ++i) {
        payload.bytes[i] = static_cast<std::byte>(i);
    }

    const Event event = makeEvent(payload);
    const FullPayload decoded = eventPayload<FullPayload>(event);
    CHECK(decoded.bytes == payload.bytes);
}

TEST_CASE("정의한 이벤트 타입의 ID는 서로 다르다") {
    constexpr std::array<EventTypeId, 4> kIds{kEventTypeId<MoveRequest>, kEventTypeId<MoveResult>,
                                              kEventTypeId<Shutdown>, kEventTypeId<FullPayload>};

    for (std::size_t left = 0; left < kIds.size(); ++left) {
        for (std::size_t right = left + 1; right < kIds.size(); ++right) {
            CHECK(kIds[left] != kIds[right]);
        }
    }
}
