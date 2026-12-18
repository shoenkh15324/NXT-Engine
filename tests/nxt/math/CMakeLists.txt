# tests/nxt/math/CMakeLists.txt

add_executable(nxt_math_tests
    main.cpp
    vec3_test.cpp
    vec4_test.cpp
    mat4_test.cpp
    aabb_test.cpp
    frustum_test.cpp
    transform_test.cpp
)

target_link_libraries(nxt_math_tests PRIVATE
    nxt_math
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_math_tests
    PREFIX "math"
    TIMEOUT 60
    LABELS default
    SOURCES
        vec3_test.cpp
        vec4_test.cpp
        mat4_test.cpp
        aabb_test.cpp
        frustum_test.cpp
        transform_test.cpp
)
