#include <cstddef>
#include <cstdint>
#include <doctest/doctest.h>
#include <nxt/core/event/dispatcher.hpp>
#include <nxt/core/event/event.hpp>

namespace {

using nxt::core::event::Dispatcher;
using nxt::core::event::DispatchResult;
using nxt::core::event::Event;
using nxt::core::event::EventHandler;
using nxt::core::event::eventPayload;
using nxt::core::event::EventTypeId;
using nxt::core::event::kEventTypeId;
using nxt::core::event::kInvalidEventTypeId;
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

} // namespace

TEST_CASE("등록한 타입의 핸들러가 이벤트마다 한 번 호출된다.") {
    Dispatcher dispatcher;
    std::size_t calls = 0;
    MoveRequest received{};

    REQUIRE(dispatcher.addHandler<MoveRequest>([&](const MoveRequest& request) {
        ++calls;
        received = request;
    }));

    CHECK(dispatcher.hasHandler(kEventTypeId<MoveRequest>));
    CHECK(dispatcher.handlerCount() == 1);

    const Event event = makeEvent(MoveRequest{7, 1.5f, -2.0f});
    CHECK(dispatcher.dispatch(event) == DispatchResult::Dispatched);
    CHECK(calls == 1);
    CHECK(received.entity == 7);
    CHECK(received.dx == doctest::Approx(1.5f));
    CHECK(received.dy == doctest::Approx(-2.0f));

    CHECK(dispatcher.dispatch(event) == DispatchResult::Dispatched);
    CHECK(calls == 2);
}

TEST_CASE("미등록 타입은 Unregistered로 거부되고 핸들러가 호출되지 않는다.") {
    Dispatcher dispatcher;
    std::size_t calls = 0;
    REQUIRE(dispatcher.addHandler<MoveRequest>([&](const MoveRequest&) { ++calls; }));

    const Event event = makeEvent(MoveResult{1, -1});
    CHECK(dispatcher.dispatch(event) == DispatchResult::Unregistered);
    CHECK(calls == 0);
    CHECK_FALSE(dispatcher.hasHandler(kEventTypeId<MoveResult>));
}

TEST_CASE("무효 타입 이벤트는 InvalidEvent로 거부된다.") {
    Dispatcher dispatcher;
    std::size_t calls = 0;
    REQUIRE(dispatcher.addHandler<MoveRequest>([&](const MoveRequest&) { ++calls; }));

    const Event event{};
    CHECK_FALSE(event.valid());
    CHECK(dispatcher.dispatch(event) == DispatchResult::InvalidEvent);
    CHECK(calls == 0);
}

TEST_CASE("같은 타입을 두 번 등록하면 기존 핸들러를 유지한다.") {
    Dispatcher dispatcher;
    int first = 0;
    int second = 0;

    REQUIRE(dispatcher.addHandler<MoveRequest>([&](const MoveRequest&) { ++first; }));
    CHECK_FALSE(dispatcher.addHandler<MoveRequest>([&](const MoveRequest&) { ++second; }));
    CHECK(dispatcher.handlerCount() == 1);

    CHECK(dispatcher.dispatch(makeEvent(MoveRequest{})) == DispatchResult::Dispatched);
    CHECK(first == 1);
    CHECK(second == 0);
}

TEST_CASE("무효 ID나 빈 핸들러는 등록되지 않는다.") {
    Dispatcher dispatcher;

    CHECK_FALSE(dispatcher.addHandler(kInvalidEventTypeId, [](const Event&) {}));
    CHECK_FALSE(dispatcher.addHandler(kEventTypeId<MoveRequest>, EventHandler{}));
    CHECK_FALSE(dispatcher.hasHandler(kInvalidEventTypeId));
    CHECK(dispatcher.handlerCount() == 0);
}

TEST_CASE("명시한 타입 ID로 등록하고 그 ID의 이벤트를 디스패치한다.") {
    Dispatcher dispatcher;
    constexpr EventTypeId kCustomType = 1234;
    std::uint32_t entity = 0;

    REQUIRE(dispatcher.addHandler(kCustomType,
                                  [&](const Event& event) { entity = eventPayload<MoveResult>(event).entity; }));

    const Event event = makeEvent(kCustomType, MoveResult{9, 0});
    CHECK(dispatcher.dispatch(event) == DispatchResult::Dispatched);
    CHECK(entity == 9);
    CHECK(dispatcher.hasHandler(kCustomType));
}

TEST_CASE("여러 타입을 등록하면 각 이벤트가 자기 핸들러로만 간다.") {
    Dispatcher dispatcher;
    int moveCalls = 0;
    int resultCalls = 0;

    REQUIRE(dispatcher.addHandler<MoveRequest>([&](const MoveRequest&) { ++moveCalls; }));
    REQUIRE(dispatcher.addHandler<MoveResult>([&](const MoveResult&) { ++resultCalls; }));
    REQUIRE(dispatcher.addHandler<Shutdown>([](Shutdown) {}));

    CHECK(dispatcher.dispatch(makeEvent(MoveRequest{})) == DispatchResult::Dispatched);
    CHECK(dispatcher.dispatch(makeEvent(MoveResult{})) == DispatchResult::Dispatched);
    CHECK(dispatcher.dispatch(makeEvent(MoveResult{})) == DispatchResult::Dispatched);
    CHECK(dispatcher.dispatch(makeEvent(Shutdown{})) == DispatchResult::Dispatched);

    CHECK(moveCalls == 1);
    CHECK(resultCalls == 2);
    CHECK(dispatcher.handlerCount() == 3);
}

TEST_CASE("상태를 캡처한 핸들러를 호출한다.") {
    Dispatcher dispatcher;
    std::uint32_t total = 0;

    REQUIRE(dispatcher.addHandler<MoveResult>([&total](const MoveResult& result) { total += result.entity; }));

    CHECK(dispatcher.dispatch(makeEvent(MoveResult{3, 0})) == DispatchResult::Dispatched);
    CHECK(dispatcher.dispatch(makeEvent(MoveResult{4, 0})) == DispatchResult::Dispatched);
    CHECK(total == 7);
}
