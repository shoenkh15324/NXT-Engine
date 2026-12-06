# cmake/CompilerCache.cmake

# 컴파일러 캐시(ccache/sccache) 자동 감지 및 설정
# 이 모듈은 프로젝트 루트 CMakeLists.txt의 project() 직후에 include해야 합니다.

include_guard(GLOBAL)

# 캐시 사용 여부. OFF면 자동 감지/설정 안 함.
option(NXT_USE_COMPILER_CACHE "Use ccache/sccache when available" ON)

# 명시적 캐시 프로그램 경로. 비어 있으면 PATH에서 자동 감지.
set(NXT_COMPILER_CACHE_PROGRAM "" CACHE FILEPATH
    "Explicit ccache/sccache path. Empty = auto-detect from PATH.")

if(NOT NXT_USE_COMPILER_CACHE)
    message(STATUS "NXT: compiler cache disabled by option")
    return()
endif()

# 프리셋/CLI/환경에서 이미 CMAKE_*_COMPILER_LAUNCHER가 지정되어 있으면
# 그 값을 존중하고 덮어쓰지 않습니다.
if(CMAKE_C_COMPILER_LAUNCHER OR CMAKE_CXX_COMPILER_LAUNCHER)
    message(STATUS "NXT: compiler cache already configured externally; skipping auto-detect")
    return()
endif()

# 사용자가 캐시 변수로 명시 경로를 주면 그 값을 사용
if(NOT NXT_COMPILER_CACHE_PROGRAM)
    # 플랫폼별 선호 순서
    if(MSVC)
        set(_nxt_cache_names sccache ccache)
    else()
        set(_nxt_cache_names ccache sccache)
    endif()

    find_program(NXT_COMPILER_CACHE_PROGRAM_AUTO NAMES ${_nxt_cache_names})
    if(NXT_COMPILER_CACHE_PROGRAM_AUTO)
        set(NXT_COMPILER_CACHE_PROGRAM "${NXT_COMPILER_CACHE_PROGRAM_AUTO}" CACHE FILEPATH
            "Explicit ccache/sccache path. Empty = auto-detect from PATH." FORCE)
    endif()
endif()

# 감지된 게 없으면 조용히 비활성 (빌드 실패 안 함)
if(NOT NXT_COMPILER_CACHE_PROGRAM)
    message(STATUS "NXT: compiler cache not found in PATH; building without ccache/sccache")
    return()
endif()

# 감지/지정된 프로그램을 런처로 설정
set(CMAKE_C_COMPILER_LAUNCHER "${NXT_COMPILER_CACHE_PROGRAM}" CACHE STRING "C compiler launcher" FORCE)
set(CMAKE_CXX_COMPILER_LAUNCHER "${NXT_COMPILER_CACHE_PROGRAM}" CACHE STRING "C++ compiler launcher" FORCE)

# MSVC + ccache/sccache는 /Z7(Embedded PDB)이 안전하고 적중률도 높음
if(MSVC AND NOT CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded" CACHE STRING "MSVC debug info format" FORCE)
endif()

message(STATUS "NXT: compiler cache = ${NXT_COMPILER_CACHE_PROGRAM}")
