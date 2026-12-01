# tests/nxt/cmake/DiscoverTestsBySource.cmake
#
# NxtDiscoverTestsBySource.cmake가 빌드 후 호출한다.
# 각 소스 파일에 대해 `--source-file=*<source> --list-test-cases`를 실행하고,
# <prefix>::<module>::<test case> 이름으로 add_test를 생성한다.
# 테스트 이름 자체에 '/'가 들어갈 수 있어 구분자는 '::'를 쓴다.

if(NOT EXISTS "${TEST_EXECUTABLE}")
    message(FATAL_ERROR "테스트 실행 파일이 없다: ${TEST_EXECUTABLE}")
endif()

set(script)
set(discovered_tests)

function(nxt_add_command NAME)
    set(_args "")
    foreach(_arg ${ARGN})
        if(_arg MATCHES "[^-./:a-zA-Z0-9_]")
            set(_args "${_args} [==[${_arg}]==]")
        else()
            set(_args "${_args} ${_arg}")
        endif()
    endforeach()
    set(script "${script}${NAME}(${_args})\n" PARENT_SCOPE)
endfunction()

string(REPLACE "|" ";" TEST_SOURCES "${TEST_SOURCES}")

foreach(source IN LISTS TEST_SOURCES)
    get_filename_component(module "${source}" NAME_WE)
    string(REGEX REPLACE "_test$" "" module "${module}")

    # '/'를 '*'로 바꿔 Windows의 '\\' 경로와도 매칭되게 한다.
    string(REPLACE "/" "*" source_filter "${source}")

    execute_process(
        COMMAND "${TEST_EXECUTABLE}" "--source-file=*${source_filter}" --list-test-cases
        OUTPUT_VARIABLE output
        RESULT_VARIABLE result
        WORKING_DIRECTORY "${TEST_WORKING_DIR}"
    )
    if(NOT result EQUAL 0)
        message(FATAL_ERROR
            "'${TEST_EXECUTABLE}'에서 '${source}'의 테스트 목록을 얻지 못했다.\n"
            "Result: ${result}\n"
            "Output: ${output}"
        )
    endif()

    string(REPLACE "\r" "" output "${output}")
    string(REPLACE "\n" ";" lines "${output}")

    foreach(line IN LISTS lines)
        if(line STREQUAL "===============================================================================")
            continue()
        endif()
        if(line MATCHES "^\\[doctest\\] ")
            continue()
        endif()
        if(line STREQUAL "")
            continue()
        endif()

        set(test_name "${TEST_PREFIX}::${module}::${line}")
        string(REPLACE "," "\\," test_case "${line}")

        nxt_add_command(add_test
            "${test_name}"
            "${TEST_EXECUTABLE}"
            "--test-case=${test_case}"
        )
        nxt_add_command(set_tests_properties
            "${test_name}"
            PROPERTIES
            WORKING_DIRECTORY "${TEST_WORKING_DIR}"
            TIMEOUT "${TEST_TIMEOUT}"
            LABELS "${TEST_LABELS}"
        )
        list(APPEND discovered_tests "${test_name}")
    endforeach()
endforeach()

nxt_add_command(set "${TEST_TARGET}_TESTS" ${discovered_tests})
file(WRITE "${CTEST_FILE}" "${script}")
