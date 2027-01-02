add_executable(sandbox
    main.cpp
    options.cpp
    camera_setup.cpp
    engine_factory.cpp
    app_runner.cpp
    scene.cpp
    stress.cpp
    benchmark_report.cpp
    feature_report.cpp
)

# nxt_core를 직접 링크한다. main.cpp가 nxt/core를 include하므로
# nxt_platform의 public 전이에 의존하지 않는다.
target_link_libraries(sandbox PRIVATE
    nxt_core
    nxt_platform
    nxt_assets
    nxt_renderer
    nxt_engine
    nxt_app_common
)

# GLSL을 SPIR-V로 컴파일한다.
# nxt_add_shader는 CMAKE_CURRENT_SOURCE_DIR 기준으로 소스를 찾으므로,
# 이 디렉터리에서 루트 shaders/까지의 상대 경로를 넘긴다.
nxt_add_shaders(NXT_SCENE_SPV
    ../../shaders/scene/scene.vert
    ../../shaders/scene/scene_instanced.vert
    ../../shaders/scene/scene.frag
    ../../shaders/scene/scene_indirect.vert
    ../../shaders/scene/scene_indirect.frag
    ../../shaders/scene/pertexture/scene_pertexture.vert
    ../../shaders/scene/pertexture/scene_pertexture_instanced.vert
    ../../shaders/scene/pertexture/scene_pertexture.frag
    ../../shaders/scene/pertexture/scene_pertexture_indirect.vert
    ../../shaders/scene/pertexture/scene_pertexture_indirect.frag
    ../../shaders/environment/sky.vert
    ../../shaders/environment/sky.frag
    ../../shaders/environment/sky_cubemap.frag
    ../../shaders/environment/grid.vert
    ../../shaders/environment/grid.frag
    ../../shaders/shadow/shadow.vert
    ../../shaders/shadow/shadow.frag
    ../../shaders/compute/indirect_compact.comp
    ../../shaders/compute/postprocess_gain.comp
    ../../shaders/compute/indirect_cull.comp
    ../../shaders/compute/particle_update.comp
    ../../shaders/compute/volume_update.comp
    ../../shaders/compute/volume_sample.comp
    ../../shaders/particle/particle_volume.vert
    ../../shaders/particle/particle_volume.frag
    ../../shaders/ibl/ibl_irradiance.comp
    ../../shaders/ibl/ibl_prefilter.comp
    ../../shaders/ibl/ibl_brdf.comp
    ../../shaders/postprocess/postprocess.vert
    ../../shaders/postprocess/bloom_extract.frag
    ../../shaders/postprocess/bloom_blur.frag
    ../../shaders/postprocess/tonemap.frag
    ../../shaders/volumetric/volume_ray_march.frag
    ../../shaders/ui/ui.vert
    ../../shaders/ui/ui.frag
)

# 생성된 .spv를 타깃 소스로 등록한다.
# .spv는 C++ 컴파일 대상이 아니라 custom command의 출력이며,
# 이 줄이 있어야 빌드 전에 SPIR-V 생성 규칙이 실행된다.
target_sources(sandbox PRIVATE ${NXT_SCENE_SPV})

# 실행 파일 옆 shaders/ 디렉토리로 복사한다 (규칙은 CompileShaders.cmake).
nxt_deploy_shaders(sandbox ${NXT_SCENE_SPV})

if(WIN32)
    set(NXT_SANDBOX_PLATFORM_NAME "Windows x64")
elseif(UNIX AND NOT APPLE)
    set(NXT_SANDBOX_PLATFORM_NAME "Linux x64")
else()
    set(NXT_SANDBOX_PLATFORM_NAME "Unknown")
endif()

target_compile_definitions(sandbox PRIVATE
    NXT_VERSION_STRING="${PROJECT_VERSION}"
    NXT_PLATFORM_NAME="${NXT_SANDBOX_PLATFORM_NAME}"
    $<$<CONFIG:Debug>:NXT_BUILD_TYPE="Debug">
    $<$<CONFIG:Release>:NXT_BUILD_TYPE="Release">
    $<$<CONFIG:RelWithDebInfo>:NXT_BUILD_TYPE="RelWithDebInfo">
    $<$<CONFIG:MinSizeRel>:NXT_BUILD_TYPE="MinSizeRel">

    # 셰이더 로딩 경로. 실행 파일 위치 기준 절대 경로이다.
    NXT_SHADER_DIR="$<TARGET_FILE_DIR:sandbox>/shaders"

    # 기본 데모 씬이 쓰는 앱 콘텐츠의 저장소 기준 절대 경로이다.
    # 작업 디렉터리와 무관하게 인자 없이 실행해도 앱 콘텐츠를 찾게 한다.
    NXT_CONTENT_DIR="${PROJECT_SOURCE_DIR}/content"

    # 스트레스·회귀 테스트가 쓰는 테스트 fixture의 저장소 기준 절대 경로이다.
    NXT_FIXTURES_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
)
