# src/nxt/assets/CMakeLists.txt

# 애셋을 디스크에서 읽고 CPU 측 데이터로 만드는 계층이다.
# GPU 리소스를 만들지 않는다. 그 경계는 nxt_renderer/world가 가진다.
# 따라서 nxt_graphics에 의존하지 않는다.

include(FetchContent)

# cgltf v1.15, commit 360db1a95480fe102ae9c69b27c5d101167ff5ba (MIT)
FetchContent_Declare(cgltf
    URL https://github.com/jkuhlmann/cgltf/archive/360db1a95480fe102ae9c69b27c5d101167ff5ba.tar.gz
    URL_HASH SHA256=445d135cf793232ae6a585ca1404e4ff28d4f4dbca070689034fe780370ac84a
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(cgltf)

add_library(nxt_assets STATIC
    asset_manager.cpp
    async_mesh_loader.cpp
    gltf/gltf_loader.cpp
    gltf/cgltf_impl.c
)

target_sources(nxt_assets
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS "${PROJECT_SOURCE_DIR}/src"
        FILES
            events.hpp
            asset_manager.hpp
            async_mesh_loader.hpp
            gltf/gltf_contract.hpp
            gltf/gltf_loader.hpp
            types/asset_type.hpp
            types/cpu_mesh.hpp
)

target_include_directories(nxt_assets
    PUBLIC "${PROJECT_SOURCE_DIR}/src"
)
target_include_directories(nxt_assets
    SYSTEM PRIVATE "${cgltf_SOURCE_DIR}"
)

target_link_libraries(nxt_assets
    PUBLIC nxt_core
    PUBLIC nxt_platform
)

if(MSVC)
    target_compile_options(nxt_assets PRIVATE /W4)
else()
    target_compile_options(nxt_assets PRIVATE -Wall -Wextra)
endif()
