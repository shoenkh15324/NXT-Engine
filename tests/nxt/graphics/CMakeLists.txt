# tests/nxt/graphics/CMakeLists.txt

add_executable(nxt_graphics_tests
    main.cpp
    enums_test.cpp
    handle_test.cpp
    types_test.cpp
)

target_link_libraries(nxt_graphics_tests PRIVATE
    nxt_math
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_graphics_tests
    PREFIX "graphics"
    TIMEOUT 60
    LABELS default
    SOURCES
        enums_test.cpp
        handle_test.cpp
        types_test.cpp
)
