#include <cstddef>
#include <doctest/doctest.h>
#include <nxt/core/diagnostics/profiler.hpp>
#include <span>
#include <string_view>

namespace {

namespace diag = nxt::core::diag;

/**
 * @brief 테스트가 끝날 때 이 스레드의 현재 Profiler를 비운다.
 *
 * Profiler::setCurrent는 thread_local이라 테스트가 남긴 포인터가 다음 테스트로
 * 이어진다. Scope가 매달린 포인터를 쓰지 않도록 소멸자에서 반드시 해제한다.
 */
class CurrentProfilerGuard final {
public:
    explicit CurrentProfilerGuard(diag::Profiler* profiler) noexcept {
        diag::Profiler::setCurrent(profiler);
    }

    ~CurrentProfilerGuard() {
        diag::Profiler::setCurrent(nullptr);
    }

    CurrentProfilerGuard(const CurrentProfilerGuard&) = delete;
    CurrentProfilerGuard& operator=(const CurrentProfilerGuard&) = delete;
    CurrentProfilerGuard(CurrentProfilerGuard&&) = delete;
    CurrentProfilerGuard& operator=(CurrentProfilerGuard&&) = delete;
};

} // namespace

TEST_CASE("Profiler는 기본적으로 꺼져 있다.") {
    const diag::Profiler profiler;
    CHECK_FALSE(profiler.enabled());
}

TEST_CASE("비활성 Profiler는 Scope 표본을 남기지 않는다.") {
    diag::Profiler profiler;
    const CurrentProfilerGuard guard{&profiler};

    profiler.beginFrame();
    {
        const diag::Scope scope{"record"};
    }
    profiler.endFrame();

    CHECK(profiler.samples().empty());
}

TEST_CASE("활성 Profiler는 Scope의 이름을 기록하고 endScope가 시간을 채운다.") {
    diag::Profiler profiler;
    const CurrentProfilerGuard guard{&profiler};
    profiler.setEnabled(true);

    profiler.beginFrame();
    {
        const diag::Scope scope{"record"};
    }
    profiler.endFrame();

    const std::span<const diag::Sample> samples = profiler.samples();
    REQUIRE(samples.size() == 1);
    CHECK(std::string_view{samples[0].name} == "record");

    // 시간은 시계 해상도에 따라 0일 수 있으므로 직접 채운 값으로 endScope를 확인한다.
    profiler.beginFrame();
    const std::size_t index = profiler.beginScope("submit");
    REQUIRE(index != diag::Profiler::kNoScope);
    profiler.endScope(index, 1234);
    REQUIRE(profiler.samples().size() == 1);
    CHECK(profiler.samples()[0].ns == 1234);
}

TEST_CASE("beginFrame 전의 Scope는 기록되지 않는다.") {
    diag::Profiler profiler;
    const CurrentProfilerGuard guard{&profiler};
    profiler.setEnabled(true);

    {
        const diag::Scope scope{"record"};
    }

    CHECK(profiler.samples().empty());
}

TEST_CASE("현재 Profiler가 없으면 Scope는 아무 일도 하지 않는다.") {
    diag::Profiler profiler;
    const CurrentProfilerGuard guard{nullptr};
    profiler.setEnabled(true);
    profiler.beginFrame();

    {
        const diag::Scope scope{"record"};
    }

    profiler.endFrame();
    CHECK(profiler.samples().empty());
}

TEST_CASE("한 프레임의 표본 수를 넘으면 조용히 버린다.") {
    diag::Profiler profiler;
    const CurrentProfilerGuard guard{&profiler};
    profiler.setEnabled(true);

    profiler.beginFrame();
    for (std::size_t index = 0; index < diag::kMaxSamplesPerFrame; ++index) {
        CHECK(profiler.beginScope("sample") == index);
    }
    CHECK(profiler.beginScope("overflow") == diag::Profiler::kNoScope);
    CHECK(profiler.samples().size() == diag::kMaxSamplesPerFrame);
}

TEST_CASE("setEnabled(false) 이후에는 표본이 남지 않는다.") {
    diag::Profiler profiler;
    const CurrentProfilerGuard guard{&profiler};
    profiler.setEnabled(true);

    profiler.beginFrame();
    {
        const diag::Scope scope{"on"};
    }
    profiler.endFrame();
    REQUIRE(profiler.samples().size() == 1);

    profiler.setEnabled(false);
    profiler.beginFrame();
    {
        const diag::Scope scope{"off"};
    }
    profiler.endFrame();
    CHECK(profiler.samples().empty());
}
