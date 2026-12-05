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

string(REPLACE "," ";" TEST_SOURCES "${TEST_SOURCES}")

foreach(source IN LISTS TEST_SOURCES)
    get_filename_component(module "${source}" NAME_WE)
    string(REGEX REPLACE "_test$" "" module "${module}")

    # '/'를 '*'로 바꿔 Windows의 '\\' 경로와도 매칭되게 한다.
    string(REPLACE "/" "*" source_filter "${source}")

    # OUTPUT_VARIABLE로 받으면 Windows에서 자식 프로세스의 UTF-8 출력을 시스템 코드
    # 페이지(CP949)로 해석해 한글 이름이 깨지고 일부 바이트가 '?'로 유실된다.
    # OUTPUT_FILE은 바이트를 그대로 쓰므로, 파일을 UTF-8로 읽어 플랫폼과 무관하게
    # 테스트 이름을 보존한다.
    set(list_file "${CTEST_FILE}.list")
    execute_process(
        COMMAND "${TEST_EXECUTABLE}" "--source-file=*${source_filter}" --list-test-cases
        OUTPUT_FILE "${list_file}"
        RESULT_VARIABLE result
        WORKING_DIRECTORY "${TEST_WORKING_DIR}"
    )
    if(EXISTS "${list_file}")
        file(READ "${list_file}" output ENCODING UTF-8)
        file(REMOVE "${list_file}")
    else()
        set(output "")
    endif()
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

# 테스트 이름은 Test Explorer의 항목 ID이자 `--test-case=` 인자다. 같은 이름이 두 번
# 나오면 트리에서 하나가 사라지고, 실행할 때 두 케이스가 함께 선택된다. doctest는
# 중복 이름을 허용하므로 여기서 알려 준다.
foreach(_test_name IN LISTS discovered_tests)
    list(FIND _seen_tests "${_test_name}" _found)
    if(_found EQUAL -1)
        list(APPEND _seen_tests "${_test_name}")
    else()
        list(APPEND _duplicate_tests "${_test_name}")
    endif()
endforeach()
if(_duplicate_tests)
    message(WARNING
        "${TEST_TARGET}: 테스트 이름이 중복되어 Test Explorer 트리에서 일부가 보이지 않는다. "
        "소스의 TEST_CASE 이름을 고유하게 만들어라: ${_duplicate_tests}"
    )
endif()

nxt_add_command(set "${TEST_TARGET}_TESTS" ${discovered_tests})
file(WRITE "${CTEST_FILE}" "${script}")
