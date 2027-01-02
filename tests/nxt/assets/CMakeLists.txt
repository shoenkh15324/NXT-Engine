# tests/nxt/assets/CMakeLists.txt

set(NXT_ASSETS_TEST_SOURCES
    gltf/gltf_contract_test.cpp
    loading/asset_manager_test.cpp
    gltf/gltf_loader_test.cpp
    loading/async_asset_loader_test.cpp
    texture/texture_contract_test.cpp
    texture/texture_loader_test.cpp
    texture/async_texture_loader_test.cpp
    dataset/dataset_contract_test.cpp
    dataset/dataset_parser_test.cpp
    dataset/dataset_service_test.cpp
    dataset/dataset_volume_mapping_test.cpp
    dataset/data_parameter_test.cpp
    dataset/dataset_reference_test.cpp
    loading/async_dataset_loader_test.cpp
)

add_executable(nxt_assets_tests
    main.cpp
    ${NXT_ASSETS_TEST_SOURCES}
)

target_link_libraries(nxt_assets_tests PRIVATE
    nxt_assets
    doctest::doctest
)

# fixture와 계약 문서는 저장소에 있으므로 빌드 디렉터리로 복사하지 않고
# 소스 트리의 절대 경로를 그대로 넘긴다. fixture는 테스트 전용이며
# 엔진 콘텐츠(`content/`)와 섞지 않는다.
target_compile_definitions(nxt_assets_tests PRIVATE
    NXT_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests"
    NXT_DOCS_DIR="${PROJECT_SOURCE_DIR}/docs"
)

nxt_discover_tests_by_source(nxt_assets_tests
    PREFIX "assets"
    TIMEOUT 30
    LABELS default
    SOURCES ${NXT_ASSETS_TEST_SOURCES}
)
