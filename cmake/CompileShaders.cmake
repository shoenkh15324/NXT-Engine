# cmake/CompileShaders.cmake

# GLSL을 SPIR-V로 컴파일한다. 컴파일러는 find_package(Vulkan)이 준다.
#
# 사용법:
#   nxt_add_shader(VAR_NAME shaders/scene/scene.vert)
#   target_sources(... PRIVATE ${VAR_NAME})
#
# 출력은 ${CMAKE_CURRENT_BINARY_DIR} 아래에 .spv로 생성된다.
# 소스 헤더의 include 경로는 -I로 넘기지 않는다. NXT의 셰이더는 상대 경로
# include를 쓰지 않는다.

if(NOT Vulkan_GLSLANG_VALIDATOR_EXECUTABLE)
    message(FATAL_ERROR
        "glslangValidator not found. find_package(Vulkan) did not provide it.")
endif()

function(nxt_add_shader out_var source)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
        message(FATAL_ERROR "shader not found: ${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    endif()

    # 확장자를 포함해야 한다. NAME_WE를 쓰면 scene.vert와 scene.frag가
    # 둘 다 triangle.spv가 되어 custom command 출력이 충돌한다.
    get_filename_component(shader_name "${source}" NAME)
    set(spv "${CMAKE_CURRENT_BINARY_DIR}/${shader_name}.spv")

    add_custom_command(
        OUTPUT "${spv}"
        COMMAND "${Vulkan_GLSLANG_VALIDATOR_EXECUTABLE}"
                -V "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
                -o "${spv}"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${source}"
        COMMENT "Compiling shader ${shader_name}"
        VERBATIM
    )

    set(${out_var} "${spv}" PARENT_SCOPE)
endfunction()

# 여러 셰이더를 한 번에 등록한다.
#   nxt_add_shaders(VAR_NAME shaders/scene/a.vert shaders/environment/b.frag)
function(nxt_add_shaders out_var)
    set(outputs "")
    foreach(shader IN LISTS ARGN)
        nxt_add_shader(single "${shader}")
        list(APPEND outputs "${single}")
    endforeach()
    set(${out_var} "${outputs}" PARENT_SCOPE)
endfunction()

# 생성된 .spv를 대상 실행 파일 옆 shaders/ 디렉토리로 복사한다.
# 복사본을 빌드 출력으로 선언하므로 셰이더만 바뀌어도 다시 복사된다.
#   nxt_deploy_shaders(sandbox ${NXT_SPV})
function(nxt_deploy_shaders target_name)
    set(copies "")
    foreach(spv IN LISTS ARGN)
        get_filename_component(shader_name "${spv}" NAME)
        list(APPEND copies "${CMAKE_CURRENT_BINARY_DIR}/shaders/${shader_name}")
    endforeach()
    add_custom_command(
        OUTPUT ${copies}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ARGN} "${CMAKE_CURRENT_BINARY_DIR}/shaders"
        DEPENDS ${ARGN}
        COMMAND_EXPAND_LISTS
    )
    target_sources(${target_name} PRIVATE ${copies})
endfunction()