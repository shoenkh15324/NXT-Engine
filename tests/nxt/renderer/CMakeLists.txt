# tests/nxt/renderer/CMakeLists.txt

# 기본 테스트 (setarch -R 없이도 통과)
add_executable(nxt_renderer_tests
    main.cpp
    camera/camera_test.cpp
    draw_list_test.cpp
    batch_list_test.cpp
    instance_upload_test.cpp
    indirect_buffer_test.cpp
    compute_queue_test.cpp
    upload_queue_test.cpp
    mesh/mesh_upload_test.cpp
    texture/texture_upload_test.cpp
    texture/texture_sampler_test.cpp
    texture/texture_registry_test.cpp
    texture/texture_budget_test.cpp
    camera/camera_controller_test.cpp
    camera/projection_test.cpp
    passes/object_push_constants_test.cpp
    passes/scene_shader_contract_test.cpp
    passes/environment_pass_test.cpp
    passes/frame_uniforms_test.cpp
    graph/render_graph_test.cpp
    graph/transient_pool_test.cpp
    shadow/shadow_matrix_test.cpp
    descriptor/bindless_heap_test.cpp
)

target_link_libraries(nxt_renderer_tests PRIVATE
    nxt_renderer
    nxt_assets
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_renderer_tests
    PREFIX "renderer"
    TIMEOUT 30
    LABELS default
    SOURCES
        camera/camera_test.cpp
        draw_list_test.cpp
        batch_list_test.cpp
        instance_upload_test.cpp
        indirect_buffer_test.cpp
        compute_queue_test.cpp
        upload_queue_test.cpp
        mesh/mesh_upload_test.cpp
        texture/texture_registry_test.cpp
        texture/texture_budget_test.cpp
        camera/camera_controller_test.cpp
        camera/projection_test.cpp
        passes/object_push_constants_test.cpp
        passes/scene_shader_contract_test.cpp
        passes/environment_pass_test.cpp
        passes/frame_uniforms_test.cpp
        graph/render_graph_test.cpp
        graph/transient_pool_test.cpp
        shadow/shadow_matrix_test.cpp
        descriptor/bindless_heap_test.cpp
)

# 스트레스/TSan 테스트 (WSL2에서는 setarch -R 필요)
# main.cpp(DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN)를 포함해 doctest 구현을 제공
add_executable(nxt_renderer_stress_tests
    main.cpp
    draw_list_test.cpp
    instance_upload_test.cpp
    indirect_buffer_test.cpp
    compute_queue_test.cpp
    upload_queue_test.cpp
    graph/render_graph_test.cpp
    graph/transient_pool_test.cpp
)

target_link_libraries(nxt_renderer_stress_tests PRIVATE
    nxt_renderer
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_renderer_stress_tests
    PREFIX "renderer_stress"
    TIMEOUT 120
    LABELS stress
    SOURCES
        draw_list_test.cpp
        instance_upload_test.cpp
        indirect_buffer_test.cpp
        compute_queue_test.cpp
        upload_queue_test.cpp
        graph/render_graph_test.cpp
        graph/transient_pool_test.cpp
)
