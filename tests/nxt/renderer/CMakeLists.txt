# tests/nxt/renderer/CMakeLists.txt

# 기본 테스트 (setarch -R 없이도 통과)
add_executable(nxt_renderer_tests
    main.cpp
    camera/camera_test.cpp
    scene/draw_list_test.cpp
    scene/batch_list_test.cpp
    upload/instance_upload_test.cpp
    indirect/indirect_buffer_test.cpp
    compute/compute_queue_test.cpp
    upload/upload_queue_test.cpp
    mesh/mesh_upload_test.cpp
    texture/texture_upload_test.cpp
    texture/texture_sampler_test.cpp
    texture/texture_registry_test.cpp
    texture/texture_budget_test.cpp
    camera/camera_controller_test.cpp
    camera/projection_test.cpp
    passes/scene/object_push_constants_test.cpp
    passes/scene/scene_shader_contract_test.cpp
    passes/environment/environment_pass_test.cpp
    passes/frame_uniforms_test.cpp
    graph/render_graph_test.cpp
    graph/transient_pool_test.cpp
    shadow/shadow_matrix_test.cpp
    descriptor/bindless_heap_test.cpp
    passes/particle/particle_volume_contract_test.cpp
    passes/volumetric/transfer_function_model_test.cpp
    passes/volumetric/volume_transfer_function_contract_test.cpp
    passes/volumetric/volumetric_ray_march_contract_test.cpp
    texture/volume_texture_contract_test.cpp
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
        scene/draw_list_test.cpp
        scene/batch_list_test.cpp
        upload/instance_upload_test.cpp
        indirect/indirect_buffer_test.cpp
        compute/compute_queue_test.cpp
        upload/upload_queue_test.cpp
        mesh/mesh_upload_test.cpp
        texture/texture_registry_test.cpp
        texture/texture_budget_test.cpp
        camera/camera_controller_test.cpp
        camera/projection_test.cpp
        passes/scene/object_push_constants_test.cpp
        passes/scene/scene_shader_contract_test.cpp
        passes/environment/environment_pass_test.cpp
        passes/frame_uniforms_test.cpp
        graph/render_graph_test.cpp
        graph/transient_pool_test.cpp
        shadow/shadow_matrix_test.cpp
        descriptor/bindless_heap_test.cpp
        passes/particle/particle_volume_contract_test.cpp
        passes/volumetric/transfer_function_model_test.cpp
        passes/volumetric/volume_transfer_function_contract_test.cpp
        passes/volumetric/volumetric_ray_march_contract_test.cpp
        texture/volume_texture_contract_test.cpp
)

# 스트레스/TSan 테스트 (WSL2에서는 setarch -R 필요)
# main.cpp(DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN)를 포함해 doctest 구현을 제공
add_executable(nxt_renderer_stress_tests
    main.cpp
    scene/draw_list_test.cpp
    upload/instance_upload_test.cpp
    indirect/indirect_buffer_test.cpp
    compute/compute_queue_test.cpp
    upload/upload_queue_test.cpp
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
        scene/draw_list_test.cpp
        upload/instance_upload_test.cpp
        indirect/indirect_buffer_test.cpp
        compute/compute_queue_test.cpp
        upload/upload_queue_test.cpp
        graph/render_graph_test.cpp
        graph/transient_pool_test.cpp
)
