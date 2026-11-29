# tests/nxt/renderer/CMakeLists.txt

# 기본 테스트 (setarch -R 없이도 통과)
add_executable(nxt_renderer_tests
    main.cpp
    draw_list_test.cpp
)

target_link_libraries(nxt_renderer_tests PRIVATE
    nxt_renderer
    doctest::doctest
)

add_test(NAME nxt_renderer_tests COMMAND nxt_renderer_tests)
set_tests_properties(nxt_renderer_tests PROPERTIES TIMEOUT 30 LABELS "renderer;default")

# 스트레스/TSan 테스트 (WSL2에서는 setarch -R 필요)
# main.cpp(DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN)를 포함해 doctest 구현을 제공
add_executable(nxt_renderer_stress_tests
    main.cpp
    draw_list_test.cpp
)

target_link_libraries(nxt_renderer_stress_tests PRIVATE
    nxt_renderer
    doctest::doctest
)

add_test(NAME nxt_renderer_stress_tests COMMAND nxt_renderer_stress_tests)
set_tests_properties(nxt_renderer_stress_tests PROPERTIES TIMEOUT 120 LABELS "renderer;stress;tsan")
