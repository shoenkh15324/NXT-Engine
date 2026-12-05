# tests/nxt/cmake/NxtDiscoverTestsBySource.cmake
#
# doctest 실행 파일의 테스트를 소스 파일별로 묶어 CTest 항목으로 등록한다.
# 테스트 이름은 <prefix>::<module>::<test case> 형식이며, CMake Tools의
# Test Explorer는 '::'를 기준으로 이 이름을 트리로 보여 준다.
# 테스트 이름 자체에 '/'가 들어갈 수 있어 '/' 대신 '::'를 쓴다.

set(NXT_DISCOVER_TESTS_BY_SOURCE_SCRIPT
    "${CMAKE_CURRENT_LIST_DIR}/DiscoverTestsBySource.cmake"
    CACHE INTERNAL "Path to the source-grouped CTest discovery script."
)

function(nxt_discover_tests_by_source TARGET)
    cmake_parse_arguments(ARG "" "PREFIX;LABELS;TIMEOUT;WORKING_DIRECTORY" "SOURCES" ${ARGN})

    if(NOT ARG_PREFIX)
        message(FATAL_ERROR "nxt_discover_tests_by_source(${TARGET}): PREFIX가 필요하다.")
    endif()
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "nxt_discover_tests_by_source(${TARGET}): SOURCES가 필요하다.")
    endif()
    if(NOT ARG_WORKING_DIRECTORY)
        set(ARG_WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    endif()

    string(SHA1 args_hash "${TARGET}|${ARG_PREFIX}|${ARG_SOURCES}")
    string(SUBSTRING "${args_hash}" 0 7 args_hash)

    set(ctest_include_file "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_by_source_include-${args_hash}.cmake")
    set(ctest_tests_file "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_by_source_tests-${args_hash}.cmake")

    # 소스 목록을 -D 하나로 넘기기 위해 ';' 대신 ','로 잇는다. 스크립트가 다시 나눈다.
    # '|'는 Windows cmd에서 인용부호가 풀리면 파이프로 해석되므로 쓰지 않는다.
    string(REPLACE ";" "," sources_arg "${ARG_SOURCES}")

    add_custom_command(
        TARGET ${TARGET}
        POST_BUILD
        BYPRODUCTS "${ctest_tests_file}"
        COMMAND "${CMAKE_COMMAND}"
                -D "TEST_TARGET=${TARGET}"
                -D "TEST_EXECUTABLE=$<TARGET_FILE:${TARGET}>"
                -D "TEST_WORKING_DIR=${ARG_WORKING_DIRECTORY}"
                -D "TEST_PREFIX=${ARG_PREFIX}"
                -D "TEST_LABELS=${ARG_LABELS}"
                -D "TEST_TIMEOUT=${ARG_TIMEOUT}"
                -D "TEST_SOURCES=${sources_arg}"
                -D "CTEST_FILE=${ctest_tests_file}"
                -P "${NXT_DISCOVER_TESTS_BY_SOURCE_SCRIPT}"
        VERBATIM
    )

    file(WRITE "${ctest_include_file}"
        "if(EXISTS \"${ctest_tests_file}\")\n"
        "  include(\"${ctest_tests_file}\")\n"
        "else()\n"
        "  add_test(${TARGET}_NOT_BUILT-${args_hash} ${TARGET}_NOT_BUILT-${args_hash})\n"
        "endif()\n"
    )

    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${ctest_include_file}")
endfunction()
