#include <doctest/doctest.h>
#include <nxt/math/vec4.hpp>

using nxt::math::dot;
using nxt::math::length;
using nxt::math::lengthSquared;
using nxt::math::normalized;
using nxt::math::Vec4;

namespace {

constexpr float kEpsilon = 1e-5f;

void checkVec4(const Vec4& actual, const Vec4& expected) {
    CHECK(actual.x == doctest::Approx(expected.x).epsilon(kEpsilon));
    CHECK(actual.y == doctest::Approx(expected.y).epsilon(kEpsilon));
    CHECK(actual.z == doctest::Approx(expected.z).epsilon(kEpsilon));
    CHECK(actual.w == doctest::Approx(expected.w).epsilon(kEpsilon));
}

} // namespace

TEST_SUITE("math::Vec4") {

    // ── 생성 ──────────────────────────────────────────────

    TEST_CASE("기본 생성 시 영 벡터를 반환한다") {
        constexpr Vec4 value{};

        CHECK(value.x == 0.0f);
        CHECK(value.y == 0.0f);
        CHECK(value.z == 0.0f);
        CHECK(value.w == 0.0f);
    }

    TEST_CASE("스칼라 생성 시 모든 성분을 같은 값으로 초기화한다") {
        constexpr Vec4 value{5.0f};

        CHECK(value.x == 5.0f);
        CHECK(value.y == 5.0f);
        CHECK(value.z == 5.0f);
        CHECK(value.w == 5.0f);
    }

    TEST_CASE("성분별 생성 시 지정한 값으로 초기화한다") {
        constexpr Vec4 value{1.0f, 2.0f, 3.0f, 4.0f};

        CHECK(value.x == 1.0f);
        CHECK(value.y == 2.0f);
        CHECK(value.z == 3.0f);
        CHECK(value.w == 4.0f);
    }

    TEST_CASE("uniform 레이아웃에 맞는 16바이트 크기와 정렬을 가진다") {
        CHECK(sizeof(Vec4) == 16);
        CHECK(alignof(Vec4) == 4);
    }

    // ── 산술 연산 ─────────────────────────────────────────

    TEST_CASE("복합 덧셈 연산으로 각 성분을 더한다") {
        Vec4 value{1.0f, 2.0f, 3.0f, 4.0f};
        value += Vec4{4.0f, 5.0f, 6.0f, 7.0f};

        checkVec4(value, Vec4{5.0f, 7.0f, 9.0f, 11.0f});
    }

    TEST_CASE("복합 뺄셈 연산으로 각 성분을 뺀다") {
        Vec4 value{5.0f, 7.0f, 9.0f, 11.0f};
        value -= Vec4{1.0f, 2.0f, 3.0f, 4.0f};

        checkVec4(value, Vec4{4.0f, 5.0f, 6.0f, 7.0f});
    }

    TEST_CASE("복합 곱셈 연산으로 모든 성분에 스칼라를 곱한다") {
        Vec4 value{1.0f, 2.0f, 3.0f, 4.0f};
        value *= 2.0f;

        checkVec4(value, Vec4{2.0f, 4.0f, 6.0f, 8.0f});
    }

    TEST_CASE("복합 나눗셈 연산으로 모든 성분을 스칼라로 나눈다") {
        Vec4 value{2.0f, 4.0f, 6.0f, 8.0f};
        value /= 2.0f;

        checkVec4(value, Vec4{1.0f, 2.0f, 3.0f, 4.0f});
    }

    TEST_CASE("덧셈 연산으로 두 벡터의 각 성분을 더한다") {
        const Vec4 result = Vec4{1.0f, 2.0f, 3.0f, 4.0f} + Vec4{4.0f, 5.0f, 6.0f, 7.0f};

        checkVec4(result, Vec4{5.0f, 7.0f, 9.0f, 11.0f});
    }

    TEST_CASE("뺄셈 연산으로 두 벡터의 각 성분을 뺀다") {
        const Vec4 result = Vec4{5.0f, 7.0f, 9.0f, 11.0f} - Vec4{1.0f, 2.0f, 3.0f, 4.0f};

        checkVec4(result, Vec4{4.0f, 5.0f, 6.0f, 7.0f});
    }

    TEST_CASE("단항 마이너스 연산으로 벡터의 방향을 반전한다") {
        const Vec4 result = -Vec4{1.0f, -2.0f, 3.0f, -4.0f};

        checkVec4(result, Vec4{-1.0f, 2.0f, -3.0f, 4.0f});
    }

    TEST_CASE("벡터와 스칼라의 곱셈을 수행한다") {
        const Vec4 result = Vec4{1.0f, 2.0f, 3.0f, 4.0f} * 2.0f;

        checkVec4(result, Vec4{2.0f, 4.0f, 6.0f, 8.0f});
    }

    TEST_CASE("스칼라와 벡터의 곱셈을 수행한다") {
        const Vec4 result = 2.0f * Vec4{1.0f, 2.0f, 3.0f, 4.0f};

        checkVec4(result, Vec4{2.0f, 4.0f, 6.0f, 8.0f});
    }

    TEST_CASE("벡터의 스칼라 나눗셈을 수행한다") {
        const Vec4 result = Vec4{2.0f, 4.0f, 6.0f, 8.0f} / 2.0f;

        checkVec4(result, Vec4{1.0f, 2.0f, 3.0f, 4.0f});
    }

    // ── 벡터 연산 ─────────────────────────────────────────

    TEST_CASE("내적으로 두 벡터의 스칼라곱을 계산한다") {
        constexpr float result = dot(Vec4{1.0f, 2.0f, 3.0f, 4.0f}, Vec4{4.0f, 5.0f, 6.0f, 7.0f});

        CHECK(result == doctest::Approx(60.0f));
    }

    TEST_CASE("서로 수직인 두 벡터의 내적은 0이다") {
        constexpr float result = dot(Vec4{1.0f, 0.0f, 0.0f, 0.0f}, Vec4{0.0f, 1.0f, 0.0f, 0.0f});

        CHECK(result == doctest::Approx(0.0f));
    }

    // ── 길이 계산 ─────────────────────────────────────────

    TEST_CASE("길이 제곱으로 벡터 크기의 제곱을 계산한다") {
        constexpr float result = lengthSquared(Vec4{2.0f, 3.0f, 6.0f, 0.0f});

        CHECK(result == doctest::Approx(49.0f));
    }

    TEST_CASE("벡터의 길이를 계산한다") {
        const float result = length(Vec4{2.0f, 3.0f, 6.0f, 0.0f});

        CHECK(result == doctest::Approx(7.0f));
    }

    TEST_CASE("영 벡터의 길이는 0이다") {
        const float result = length(Vec4{});

        CHECK(result == doctest::Approx(0.0f));
    }

    // ── 정규화 ─────────────────────────────────────────────

    TEST_CASE("정규화 결과의 길이는 1이다") {
        const Vec4 result = normalized(Vec4{3.0f, 0.0f, 4.0f, 0.0f});

        checkVec4(result, Vec4{0.6f, 0.0f, 0.8f, 0.0f});
        CHECK(length(result) == doctest::Approx(1.0f));
    }

    TEST_CASE("정규화 후에도 원래 벡터의 방향을 유지한다") {
        const Vec4 original{2.0f, 3.0f, 6.0f, 0.0f};
        const Vec4 result = normalized(original);

        CHECK(dot(original, result) > 0.0f);
        CHECK(length(result) == doctest::Approx(1.0f));
    }

    TEST_CASE("이미 정규화된 벡터를 다시 정규화해도 값이 유지된다") {
        const Vec4 original{1.0f, 0.0f, 0.0f, 0.0f};
        const Vec4 result = normalized(original);

        checkVec4(result, original);
    }
}
