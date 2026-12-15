#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string_view>
#include <vector>

namespace nxt::app::cli {

/**
 * @brief "1 이상의 십진수" 인자를 읽는다.
 *
 * from_chars는 부호를 받아들이므로 "-1"이 아주 큰 값으로 감싸인다. 빈 문자열과
 * '-'로 시작하는 값을 함께 걸러 1 이상의 십진수만 통과시킨다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
[[nodiscard]]
bool parsePositiveCount(std::string_view text, const char* option, std::uint32_t& value);

/**
 * @brief "0 이상의 십진수" 인자를 읽는다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
[[nodiscard]]
bool parseNonNegativeCount(std::string_view text, const char* option, std::uint32_t& value);

/**
 * @brief 부호 없는 64비트 십진수 인자를 읽는다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
[[nodiscard]]
bool parseUnsigned64(std::string_view text, const char* option, std::uint64_t& value);

/**
 * @brief on|off 인자를 읽는다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
[[nodiscard]]
bool parseOnOff(std::string_view text, const char* option, bool& value);

/**
 * @brief 부호 있는 실수 인자를 읽는다.
 *
 * 빈 문자열, 남는 문자, nan·inf는 거부한다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
[[nodiscard]]
bool parseFloat(std::string_view text, const char* option, float& value);

/**
 * @brief 0보다 큰 유한 실수 인자를 읽는다.
 *
 * @param[in]  text   읽을 문자열.
 * @param[in]  option 옵션 이름. 오류 메시지에 쓴다.
 * @param[out] value  읽은 값.
 * @return 유효하면 true.
 */
[[nodiscard]]
bool parsePositiveFloat(std::string_view text, const char* option, float& value);

/**
 * @brief 옵션 표 한 행이다. 이름·값 개수·변환을 들고 다닌다.
 *
 * @tparam Options 앱이 정의한 옵션 구조체.
 */
template <typename Options>
struct ArgumentSpec {
    const char* name;
    int arity;
    std::function<bool(Options&, const std::vector<std::string_view>&)> apply;
};

/**
 * @brief 옵션 표를 순서대로 적용한다.
 *
 * 모르는 인자·값 부족·변환 실패는 오류로 처리해 false를 돌려준다.
 * 옵션 조합 검사는 호출자(앱)가 이 뒤에 둔다.
 *
 * @tparam Options 앱이 정의한 옵션 구조체.
 * @param[in]  argc    인자 수.
 * @param[in]  argv    인자 배열.
 * @param[out] options 읽은 값.
 * @param[in]  specs   적용할 옵션 표.
 * @return 파싱에 성공하면 true.
 */
template <typename Options>
bool parseArgumentsWithSpecs(int argc, char* argv[], Options& options,
                             const std::vector<ArgumentSpec<Options>>& specs) {
    for (int index = 1; index < argc; ++index) {
        const std::string_view argument{argv[index]};
        const ArgumentSpec<Options>* found = nullptr;
        for (const ArgumentSpec<Options>& spec : specs) {
            if (argument == spec.name) {
                found = &spec;
                break;
            }
        }
        if (found == nullptr) {
            std::fprintf(stderr, "unknown argument: %.*s\n", static_cast<int>(argument.size()), argument.data());
            return false;
        }
        if ((index + found->arity) >= argc) {
            std::fprintf(stderr, "%s requires a value\n", found->name);
            return false;
        }
        std::vector<std::string_view> values;
        for (int offset = 1; offset <= found->arity; ++offset) {
            values.emplace_back(argv[index + offset]);
        }
        index += found->arity;
        if (!found->apply(options, values)) {
            return false;
        }
    }
    return true;
}

} // namespace nxt::app::cli
