# tests/nxt/core/CMakeLists.txt

# 기본 테스트 (setarch -R 없이도 통과)
add_executable(nxt_core_tests
    main.cpp
    handle_test.cpp
    assert_test.cpp
    log_test.cpp
    timer_test.cpp
    time_test.cpp
    allocator_test.cpp
    arena_test.cpp
    pool_test.cpp
    thread_source_test.cpp
    job_counter_test.cpp
    spsc_queue_test.cpp
    worker_test.cpp
    worker_pool_test.cpp
    scheduler_test.cpp
    parallel_test.cpp
    event_test.cpp
    mpsc_queue_test.cpp
    dispatcher_test.cpp
    event_queue_test.cpp
)

target_link_libraries(nxt_core_tests PRIVATE
    nxt_core
    doctest::doctest
)

add_test(NAME nxt_core_tests COMMAND nxt_core_tests)
set_tests_properties(nxt_core_tests PROPERTIES TIMEOUT 60 LABELS "core;default")

# 스트레스/TSan 테스트 (WSL2에서는 setarch -R 필요)
# main.cpp(DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN)를 포함해 doctest 구현을 제공
add_executable(nxt_core_stress_tests
    main.cpp
    job_stress_test.cpp
    mpsc_queue_stress_test.cpp
    event_queue_stress_test.cpp
)

target_link_libraries(nxt_core_stress_tests PRIVATE
    nxt_core
    doctest::doctest
)

add_test(NAME nxt_core_stress_tests COMMAND nxt_core_stress_tests)
set_tests_properties(nxt_core_stress_tests PROPERTIES TIMEOUT 180 LABELS "core;stress;tsan")
