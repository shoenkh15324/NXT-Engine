# apps/common/CMakeLists.txt
#
# 앱이 공통으로 쓰는 코드이다 (4-A6). 두 번째 앱이 생겨도 그대로 링크한다.
# 엔진 아래(src/nxt)가 아니라 앱 위에 둔다 — 앱은 엔진을 부르는 쪽이다.

add_library(nxt_app_common STATIC
    logging.cpp
    shader_loader.cpp
    capture.cpp
    cli/argument_parser.cpp
)

target_include_directories(nxt_app_common PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(nxt_app_common
    PUBLIC nxt_core
    PUBLIC nxt_engine
)

# 시작 배너(logging.cpp)가 쓰는 빌드 정보이다.
if(WIN32)
    set(NXT_APP_PLATFORM_NAME "Windows x64")
elseif(UNIX AND NOT APPLE)
    set(NXT_APP_PLATFORM_NAME "Linux x64")
else()
    set(NXT_APP_PLATFORM_NAME "Unknown")
endif()

target_compile_definitions(nxt_app_common PRIVATE
    NXT_VERSION_STRING="${PROJECT_VERSION}"
    NXT_PLATFORM_NAME="${NXT_APP_PLATFORM_NAME}"
    $<$<CONFIG:Debug>:NXT_BUILD_TYPE="Debug">
    $<$<CONFIG:Release>:NXT_BUILD_TYPE="Release">
    $<$<CONFIG:RelWithDebInfo>:NXT_BUILD_TYPE="RelWithDebInfo">
    $<$<CONFIG:MinSizeRel>:NXT_BUILD_TYPE="MinSizeRel">
)
