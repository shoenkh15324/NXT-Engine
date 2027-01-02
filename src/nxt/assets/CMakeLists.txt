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

# stb_image v2.30, commit 1da9ade1e66195252114f5da497f244704a6c58d
# (public domain / MIT). PNG·JPEG만 컴파일한다.
FetchContent_Declare(stb
    URL https://github.com/nothings/stb/archive/1da9ade1e66195252114f5da497f244704a6c58d.tar.gz
    URL_HASH SHA256=A7A4EA23658CF7EA7B2E7F7F499CB01BBD39D36B17EB4C08F988131405E5032A
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(stb)

add_library(nxt_stb_image STATIC
    image/stb_image_impl.c
)
target_include_directories(nxt_stb_image SYSTEM PRIVATE "${stb_SOURCE_DIR}")
if(MSVC)
    target_compile_options(nxt_stb_image PRIVATE /W0)
else()
    target_compile_options(nxt_stb_image PRIVATE -w)
endif()

add_library(nxt_assets STATIC
    loading/async_asset_loader.cpp
    gltf/gltf_loader.cpp
    gltf/gltf_uri.cpp
    gltf/gltf_container.cpp
    gltf/gltf_validate.cpp
    gltf/gltf_resolve.cpp
    gltf/cgltf_impl.c
    gltf/gltf_texture.cpp
    image/image_decoder.cpp
    ibl/ibl_probe_data.cpp
    dataset/dataset_parser.cpp
    dataset/dataset_service.cpp
    dataset/dataset_volume_mapping.cpp
    dataset/data_parameter.cpp
    dataset/dataset_reference.cpp
)

target_sources(nxt_assets
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS "${PROJECT_SOURCE_DIR}/src"
        FILES
            loading/events.hpp
            loading/asset_manager.hpp
            loading/async_asset_loader.hpp
            gltf/gltf_contract.hpp
            gltf/gltf_loader.hpp
            gltf/gltf_texture.hpp
            types/asset_type.hpp
            types/cpu_mesh.hpp
            types/cpu_image.hpp
            types/cpu_material.hpp
            types/cpu_dataset.hpp
            texture/texture_contract.hpp
            image/image_decoder.hpp
            ibl/ibl_probe_data.hpp
            dataset/dataset_contract.hpp
            dataset/dataset_parser.hpp
            dataset/dataset_service.hpp
            dataset/dataset_volume_mapping.hpp
            dataset/data_parameter.hpp
            dataset/dataset_reference.hpp
)

# gltf 구현 파일들이 공유하는 내부 헤더다. 공개 계약이 아니므로 PRIVATE으로 둔다.
target_sources(nxt_assets
    PRIVATE
        FILE_SET internal_headers
        TYPE HEADERS
        BASE_DIRS "${PROJECT_SOURCE_DIR}/src"
        FILES
            gltf/gltf_loader_internal.hpp
)

target_include_directories(nxt_assets
    PUBLIC "${PROJECT_SOURCE_DIR}/src"
)
target_include_directories(nxt_assets
    SYSTEM PRIVATE "${cgltf_SOURCE_DIR}" "${stb_SOURCE_DIR}"
)

target_link_libraries(nxt_assets
    PUBLIC nxt_core
    PUBLIC nxt_platform
    PRIVATE nxt_stb_image
    PRIVATE nxt_math
)

if(MSVC)
    target_compile_options(nxt_assets PRIVATE /W4)
else()
    target_compile_options(nxt_assets PRIVATE -Wall -Wextra)
endif()
