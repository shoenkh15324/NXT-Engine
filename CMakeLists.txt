# CMakeLists.txt (root)

cmake_minimum_required(VERSION 3.25)

project(
    NXT
    VERSION 0.1.0
    LANGUAGES C CXX
)

# ============================================================
# Language standard
# ============================================================

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)

# clangd에서 사용하는 compilation database 생성
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ============================================================
# Compiler options
# ============================================================

# 소스는 UTF-8 BOM 없이 저장한다.
# MSVC의 기본 소스 코드 페이지는 시스템 ACP이므로
# 한국어 주석이 있는 상태에서는 이 플래그가 없으면 C4819가 발생한다.
if(MSVC)
    add_compile_options(/utf-8)
endif()

# ============================================================
# Build options
# ============================================================

option(NXT_BUILD_SANDBOX "Build NXT sandbox application" ON)
option(NXT_BUILD_TESTS "Build NXT tests" OFF)

# ============================================================
# Build options
# ============================================================

# 동시성 검증(1-B9)은 ThreadSanitizer로 한다. MSVC에는 TSan이 없으므로 WSL/Linux의
# GCC/Clang에서만 켠다.
option(NXT_SANITIZE_THREAD "Build with ThreadSanitizer (GCC/Clang only)" OFF)

if(NXT_SANITIZE_THREAD)
    if(MSVC)
        message(FATAL_ERROR "ThreadSanitizer is not available with MSVC. Use the gcc-tsan preset in WSL.")
    endif()

    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=thread)
endif()

# 메모리 오류 검증은 AddressSanitizer + UndefinedBehaviorSanitizer로 한다.
# MSVC에는 GCC 방식 플래그가 없고 TSan과는 동시에 켤 수 없으므로 WSL/Linux에서만 켠다.
option(NXT_SANITIZE_ADDRESS "Build with AddressSanitizer + UndefinedBehaviorSanitizer (GCC/Clang only)" OFF)

if(NXT_SANITIZE_ADDRESS)
    if(MSVC)
        message(FATAL_ERROR "AddressSanitizer is not available with MSVC. Use the gcc-asan preset in WSL.")
    endif()
    if(NXT_SANITIZE_THREAD)
        message(FATAL_ERROR "AddressSanitizer and ThreadSanitizer cannot be combined.")
    endif()

    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
endif()

# ============================================================
# External dependencies
# ============================================================

# graphics 계층이 Vulkan에 의존하므로 configure 시점에 반드시 필요하다.
# find_package가 include 경로, 로더 라이브러리, glslang 경로를 모두 준다.
find_package(Vulkan REQUIRED)

option(NXT_USE_UI "Build neutral UI adapter and Dear ImGui backend" ON)
if(NXT_USE_UI)
    include(FetchContent)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.93.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(imgui)

    add_library(nxt_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    )
    target_include_directories(nxt_imgui PUBLIC ${imgui_SOURCE_DIR})
    target_compile_features(nxt_imgui PUBLIC cxx_std_20)
endif()

# ============================================================
# CMake modules
# ============================================================

# Vulkan::Vulkan은 include 디렉터리를 SYSTEM으로 표시하지 않는다.
# 각 모듈이 자기 쪽에서 SYSTEM으로 지정한다.
list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

include(CompileShaders)
include(CompilerCache)
include(BuildConcurrency)

# ============================================================
# Engine
# ============================================================

add_subdirectory(src/nxt)

# ============================================================
# App Common
# ============================================================

if(NXT_BUILD_SANDBOX OR NXT_BUILD_TESTS)
    add_subdirectory(apps/common)
endif()

# ============================================================
# Sandbox
# ============================================================

if(NXT_BUILD_SANDBOX)
    add_subdirectory(apps/sandbox)
endif()

# ============================================================
# Tests
# ============================================================

if(NXT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
