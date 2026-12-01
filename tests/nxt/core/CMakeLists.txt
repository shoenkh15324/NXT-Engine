# tests/nxt/core/CMakeLists.txt

# 소스 트리(src/nxt/core)와 같은 하위 디렉터리로 묶는다.
set(NXT_CORE_DEFAULT_TEST_SOURCES
    # handle
    handle/handle_test.cpp

    # memory
    memory/allocator_test.cpp
    memory/arena_test.cpp
    memory/pool_test.cpp

    # diagnostics
    diagnostics/assert_test.cpp
    diagnostics/log_test.cpp
    diagnostics/profiler_test.cpp

    # concurrency
    concurrency/spsc_queue_test.cpp
    concurrency/mpsc_queue_test.cpp

    # event
    event/event_test.cpp
    event/dispatcher_test.cpp
    event/event_queue_test.cpp

    # jobs
    jobs/thread_source_test.cpp
    jobs/job_counter_test.cpp
    jobs/worker_test.cpp
    jobs/worker_pool_test.cpp
    jobs/scheduler_test.cpp
    jobs/parallel_test.cpp

    # time
    time/time_test.cpp
    time/timer_test.cpp
)

set(NXT_CORE_STRESS_TEST_SOURCES
    concurrency/mpsc_queue_stress_test.cpp
    event/event_queue_stress_test.cpp
    jobs/job_stress_test.cpp
)

# 기본 테스트 (setarch -R 없이도 통과)
add_executable(nxt_core_tests
    main.cpp
    ${NXT_CORE_DEFAULT_TEST_SOURCES}
)

# jobs 테스트가 support/fake_thread_source.hpp를 찾을 수 있게 한다.
target_include_directories(nxt_core_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(nxt_core_tests PRIVATE
    nxt_core
    doctest::doctest
)

# TEST_CASE마다 CTest 항목을 만든다. 이름은 core::<파일>::<테스트> 형식이라
# Test Explorer에서 core 아래에 mpsc_queue, spsc_queue 같은 파일별 노드가 생긴다.
nxt_discover_tests_by_source(nxt_core_tests
    PREFIX "core"
    TIMEOUT 60
    LABELS default
    SOURCES ${NXT_CORE_DEFAULT_TEST_SOURCES}
)

# 스트레스/TSan 테스트 (WSL2에서는 setarch -R 필요)
# main.cpp(DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN)를 포함해 doctest 구현을 제공
add_executable(nxt_core_stress_tests
    main.cpp
    ${NXT_CORE_STRESS_TEST_SOURCES}
)

target_include_directories(nxt_core_stress_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(nxt_core_stress_tests PRIVATE
    nxt_core
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_core_stress_tests
    PREFIX "core_stress"
    TIMEOUT 180
    LABELS stress
    SOURCES ${NXT_CORE_STRESS_TEST_SOURCES}
)
