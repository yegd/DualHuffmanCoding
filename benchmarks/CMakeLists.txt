# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.16)
project(dhc_block_comparison LANGUAGES C)

set(FSE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/FiniteStateEntropy" CACHE PATH "FiniteStateEntropy source root")
if(NOT EXISTS "${FSE_SOURCE_DIR}/lib/fse.h")
    message(FATAL_ERROR "Set FSE_SOURCE_DIR to the FiniteStateEntropy source root")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Use a 64-bit build")
endif()

# Build separately so the FSE reference library never enters the DHC package.
set(DHC_ENABLE_PROFILING OFF CACHE BOOL "" FORCE)
add_subdirectory(.. dhc)
# Keep measurements of transition counts separate from throughput tests.
option(DHC_COUNT_LOOKUPS "Build an untimed per-transition histogram probe" OFF)
option(DHC_BENCH_SINGLE_SYMBOL "Control experiment without table fusion" OFF)
if(DHC_BENCH_SINGLE_SYMBOL)
    target_compile_definitions(dhc PRIVATE DHC_BENCH_SINGLE_SYMBOL)
endif()
if(DHC_COUNT_LOOKUPS)
    target_compile_definitions(dhc PRIVATE DHC_COUNT_LOOKUPS)
    add_executable(count_lookups count_lookups.c)
    dhc_configure_target(count_lookups)
    target_compile_definitions(count_lookups PRIVATE DHC_COUNT_LOOKUPS)
    target_include_directories(count_lookups PRIVATE ../src/lib/core ../src/lib/common ../src/lib/format)
    target_link_libraries(count_lookups PRIVATE dhc::dhc)
    return()
endif()
# Use local object names even when an external source path contains Unicode.
foreach(unit fse_compress fse_decompress entropy_common hist)
    configure_file("${FSE_SOURCE_DIR}/lib/${unit}.c" "${unit}.c" COPYONLY)
endforeach()
add_library(reference_fse STATIC fse_compress.c fse_decompress.c entropy_common.c hist.c)
target_include_directories(reference_fse PUBLIC "${FSE_SOURCE_DIR}/lib")

add_executable(compare_blocks compare_blocks.c)
target_compile_features(compare_blocks PRIVATE c_std_11)
target_include_directories(compare_blocks PRIVATE ../src/lib/core ../src/lib/common ../src/lib/format)
target_link_libraries(compare_blocks PRIVATE dhc::dhc reference_fse)
if(MSVC)
    target_compile_options(compare_blocks PRIVATE /utf-8 /W4)
else()
    target_compile_options(compare_blocks PRIVATE -Wall -Wextra)
endif()

option(DHC_COMPARE_TABLELOG12 "Also compare against FSE_compress2 with tableLog=12" OFF)
if(DHC_COMPARE_TABLELOG12)
    add_executable(compare_blocks_12 compare_blocks.c)
    dhc_configure_target(compare_blocks_12)
    target_compile_definitions(compare_blocks_12 PRIVATE DHC_COMPARE_TABLELOG12)
    target_include_directories(compare_blocks_12 PRIVATE ../src/lib/core ../src/lib/common ../src/lib/format)
    target_link_libraries(compare_blocks_12 PRIVATE dhc::dhc reference_fse)
endif()

# An opt-in container integration example, separate from timed benchmarks.
add_executable(switch_codec EXCLUDE_FROM_ALL switch_codec.c
    "${FSE_SOURCE_DIR}/lib/huf_compress.c" "${FSE_SOURCE_DIR}/lib/huf_decompress.c")
target_compile_features(switch_codec PRIVATE c_std_11)
target_link_libraries(switch_codec PRIVATE dhc::dhc reference_fse)
