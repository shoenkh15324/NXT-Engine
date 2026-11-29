# tests/nxt/renderer/CMakeLists.txt

add_executable(nxt_renderer_tests
    main.cpp
    draw_list_test.cpp
)

target_link_libraries(nxt_renderer_tests PRIVATE
    nxt_renderer
    doctest::doctest
)

add_test(NAME nxt_renderer_tests COMMAND nxt_renderer_tests)
