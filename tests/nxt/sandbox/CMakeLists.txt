# tests/nxt/sandbox/CMakeLists.txt

add_executable(nxt_sandbox_tests
    main.cpp
    options_test.cpp
    feature_report_test.cpp
    ${PROJECT_SOURCE_DIR}/apps/sandbox/options.cpp
    ${PROJECT_SOURCE_DIR}/apps/sandbox/benchmark_report.cpp
    ${PROJECT_SOURCE_DIR}/apps/sandbox/feature_report.cpp
)

target_include_directories(nxt_sandbox_tests PRIVATE ${PROJECT_SOURCE_DIR}/apps/sandbox)

target_link_libraries(nxt_sandbox_tests PRIVATE
    nxt_core
    nxt_engine
    nxt_app_common
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_sandbox_tests
    PREFIX "sandbox"
    TIMEOUT 60
    LABELS default
    SOURCES options_test.cpp feature_report_test.cpp
)
