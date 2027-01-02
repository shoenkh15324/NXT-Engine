add_library(nxt_ui STATIC
    ui_backend.cpp
)

if(NXT_USE_UI)
    target_sources(nxt_ui PRIVATE
        backends/imgui/imgui_backend.cpp
    )
    target_link_libraries(nxt_ui PRIVATE nxt_imgui)
endif()

target_sources(nxt_ui
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS "${PROJECT_SOURCE_DIR}/src"
        FILES
            ui_types.hpp
            ui_backend.hpp
            backends/imgui/imgui_backend.hpp
)

target_include_directories(nxt_ui PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(nxt_ui PUBLIC nxt_core)
target_compile_definitions(nxt_ui PUBLIC NXT_USE_UI=$<BOOL:${NXT_USE_UI}>)

if(MSVC)
    target_compile_options(nxt_ui PRIVATE /W4)
else()
    target_compile_options(nxt_ui PRIVATE -Wall -Wextra)
endif()
