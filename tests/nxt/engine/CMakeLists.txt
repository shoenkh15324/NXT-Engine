# tests/nxt/engine/CMakeLists.txt

add_executable(nxt_engine_tests
    main.cpp
    frame/frame_stats_test.cpp
    benchmark/benchmark_log_test.cpp
    material_registry_test.cpp
    features/render_features_test.cpp
    features/device_features_test.cpp
    scene/scene_proxy_test.cpp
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
    SOURCES frame/frame_stats_test.cpp benchmark/benchmark_log_test.cpp material_registry_test.cpp features/render_features_test.cpp features/device_features_test.cpp scene/scene_proxy_test.cpp
)

# 전환·종료 스트레스 (2-C5). 반복 로딩·세대 전환·종료 주입을 다룬다.
add_executable(nxt_engine_stress_tests
    main.cpp
    scene/scene_lifecycle_stress_test.cpp
)

target_link_libraries(nxt_engine_stress_tests PRIVATE
    nxt_engine
    doctest::doctest
)

target_compile_definitions(nxt_engine_stress_tests PRIVATE
    NXT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

nxt_discover_tests_by_source(nxt_engine_stress_tests
    PREFIX "engine_stress"
    TIMEOUT 180
    LABELS stress
    SOURCES scene/scene_lifecycle_stress_test.cpp
)
