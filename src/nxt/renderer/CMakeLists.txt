# src/nxt/renderer/CMakeLists.txt

# 렌더링 씬을 소유한다. GPU를 다루는 방법은 모르고 nxt_graphics에 위임한다.
# Vulkan과 Win32을 직접 include하지 않는다.

add_library(nxt_renderer STATIC
    renderer.cpp
    frame/frame_context.cpp
    scene/draw_list.cpp
    scene/batch_list.cpp
    indirect/indirect_buffer.cpp
    indirect/indirect_path.cpp
    indirect/indirect_gpu_writer.cpp
    indirect/indirect_gpu_writer_prepare.cpp
    indirect/indirect_gpu_writer_verify.cpp
    compute/compute_queue.cpp
    upload/upload_queue.cpp
    upload/instance_upload.cpp
    camera/camera.cpp
    camera/camera_controller.cpp
    world/world.cpp
    passes/copy_pass.cpp
    passes/frame_uniforms.cpp
    passes/scene/scene_shader_contract.cpp
    passes/scene/scene_pass.cpp
    passes/scene/scene_pass_record.cpp
    passes/environment/environment_pass.cpp
    passes/shadow/shadow_pass.cpp
    passes/particle/particle_volume_pass.cpp
    passes/particle/particle_volume_render_pass.cpp
    passes/volumetric/volumetric_ray_march_pass.cpp
    passes/volumetric/transfer_function_model.cpp
    passes/postprocess/compute_pass.cpp
    passes/postprocess/post_process_pass.cpp
    passes/volumetric/volume_transfer_function.cpp
    passes/ui/ui_pass.cpp
    mesh/mesh_upload.cpp
    mesh/mesh_registry.cpp
    texture/texture_upload.cpp
    texture/texture_registry.cpp
    texture/volume_texture.cpp
    graph/render_graph.cpp
    graph/transient_pool.cpp
    graph/renderer_graph.cpp
    shadow/shadow_matrix.cpp
    descriptor/bindless_heap.cpp
    descriptor/material_set.cpp
    ibl/ibl_probe.cpp
)

target_sources(nxt_renderer
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS "${PROJECT_SOURCE_DIR}/src"
        FILES
            renderer.hpp
            renderer_desc.hpp
            renderer_stats.hpp
            frame/frame_context.hpp
            scene/draw_list.hpp
            scene/batch_list.hpp
            upload/instance_upload.hpp
            upload/upload_queue.hpp
            indirect/indirect_buffer.hpp
            indirect/indirect_path.hpp
            indirect/indirect_gpu_writer.hpp
            compute/compute_queue.hpp
            camera/camera.hpp
            camera/camera_controller.hpp
            camera/projection.hpp
            mesh/mesh.hpp
            mesh/mesh_upload.hpp
            mesh/mesh_handle.hpp
            mesh/mesh_registry.hpp
            texture/texture_handle.hpp
            texture/texture_upload.hpp
            texture/texture_registry.hpp
            texture/texture_sampler.hpp
            texture/volume_texture.hpp
            world/scene_proxy.hpp
            world/world.hpp
            passes/render_pass.hpp
            passes/copy_pass.hpp
            passes/frame_uniforms.hpp
            shadow/shadow_params.hpp
            graph/render_graph.hpp
            graph/transient_pool.hpp
            shadow/shadow_matrix.hpp
            descriptor/bindless_heap.hpp
            descriptor/material_set.hpp
            ibl/ibl_probe.hpp
            passes/scene/scene_pass.hpp
            passes/scene/scene_shader_contract.hpp
            passes/scene/object_push_constants.hpp
            passes/environment/environment_pass.hpp
            passes/shadow/shadow_pass.hpp
            passes/particle/particle_volume_pass.hpp
            passes/particle/particle_volume_render_pass.hpp
            passes/volumetric/volumetric_ray_march_pass.hpp
            passes/volumetric/transfer_function_model.hpp
            passes/postprocess/compute_pass.hpp
            passes/postprocess/post_process_pass.hpp
            passes/volumetric/volume_transfer_function.hpp
            passes/ui/ui_pass.hpp
)

# 같은 클래스 구현을 나눈 파일끼리만 공유하는 비공개 헤더다.
target_sources(nxt_renderer
    PRIVATE
        FILE_SET internal_headers
        TYPE HEADERS
        BASE_DIRS "${PROJECT_SOURCE_DIR}/src"
        FILES
            passes/scene/scene_pass_internal.hpp
            indirect/indirect_gpu_writer_internal.hpp
)

target_include_directories(nxt_renderer PUBLIC "${PROJECT_SOURCE_DIR}/src")

target_link_libraries(nxt_renderer
    PUBLIC nxt_core
    PUBLIC nxt_math
    PUBLIC nxt_graphics
    PUBLIC nxt_ui
    PRIVATE nxt_assets
)

# material은 4-B에서 구현과 함께 신설한다.

if(MSVC)
    target_compile_options(nxt_renderer PRIVATE /W4)
else()
    target_compile_options(nxt_renderer PRIVATE -Wall -Wextra)
endif()
