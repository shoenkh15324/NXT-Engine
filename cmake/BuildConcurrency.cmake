# cmake/BuildConcurrency.cmake

# Ninja 빌드 병렬도를 호스트 리소스에 맞춰 자동 제한합니다.
# - 코어 수 - NXT_CPU_RESERVE = 컴파일 동시 수
# - 링크 동시 수는 컴파일 / 4
# - RAM 기반 상한도 함께 적용
# - 사용자 지정 변수로 오버라이드 가능

include_guard(GLOBAL)

option(NXT_AUTO_BUILD_JOBS "Reserve CPU headroom for IDE/clangd by capping Ninja concurrency" ON)

# UI/IDE/clangd용으로 남길 논리 코어 수
set(NXT_CPU_RESERVE "4" CACHE STRING "Logical cores reserved for IDE/clangd/OS")

# 명시적 오버라이드 (비어 있으면 자동 계산)
set(NXT_BUILD_JOBS "" CACHE STRING "Max concurrent compile jobs (empty = auto)")
set(NXT_LINK_JOBS "" CACHE STRING "Max concurrent link jobs (empty = auto)")

if(NOT NXT_AUTO_BUILD_JOBS OR NOT CMAKE_GENERATOR MATCHES "Ninja")
    return()
endif()

cmake_host_system_information(RESULT _nxt_cores QUERY NUMBER_OF_LOGICAL_CORES)
if(NOT _nxt_cores OR _nxt_cores LESS 1)
    set(_nxt_cores 4)
endif()

set(_nxt_compile_jobs "${NXT_BUILD_JOBS}")
if(NOT _nxt_compile_jobs)
    # UI/IDE/clangd용으로 NXT_CPU_RESERVE개를 남긴다
    math(EXPR _nxt_compile_jobs "${_nxt_cores} - ${NXT_CPU_RESERVE}")
    if(_nxt_compile_jobs LESS 2)
        set(_nxt_compile_jobs 2)
    endif()

    # 대형 C++ TU가 1개당 약 2GB를 쓴다고 보고 RAM 상한도 적용
    cmake_host_system_information(RESULT _nxt_mem_mb QUERY TOTAL_PHYSICAL_MEMORY)
    if(_nxt_mem_mb GREATER 0)
        math(EXPR _nxt_mem_jobs "${_nxt_mem_mb} / 2048")
        if(_nxt_mem_jobs LESS 1)
            set(_nxt_mem_jobs 1)
        endif()
        if(_nxt_mem_jobs LESS _nxt_compile_jobs)
            set(_nxt_compile_jobs ${_nxt_mem_jobs})
        endif()
    endif()
endif()

set(_nxt_link_jobs "${NXT_LINK_JOBS}")
if(NOT _nxt_link_jobs)
    math(EXPR _nxt_link_jobs "${_nxt_compile_jobs} / 4")
    if(_nxt_link_jobs LESS 1)
        set(_nxt_link_jobs 1)
    endif()
endif()

# Ninja 전용 전역 job pool
set(CMAKE_JOB_POOLS "compile=${_nxt_compile_jobs};link=${_nxt_link_jobs}")
set(CMAKE_JOB_POOL_COMPILE compile)
set(CMAKE_JOB_POOL_LINK link)

message(STATUS
    "NXT: build concurrency compile=${_nxt_compile_jobs} link=${_nxt_link_jobs} "
    "(cores=${_nxt_cores}, reserve=${NXT_CPU_RESERVE})")
