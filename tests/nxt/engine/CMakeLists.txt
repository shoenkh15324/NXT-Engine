# tests/nxt/engine/CMakeLists.txt

add_executable(nxt_engine_tests
    main.cpp
    frame_stats_test.cpp
    scene_proxy_test.cpp
)

target_link_libraries(nxt_engine_tests PRIVATE
    nxt_engine
    doctest::doctest
)

target_compile_definitions(nxt_engine_tests PRIVATE
    NXT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

nxt_discover_tests_by_source(nxt_engine_tests
    PREFIX "engine"
    TIMEOUT 60
    LABELS default
    SOURCES frame_stats_test.cpp scene_proxy_test.cpp
)
