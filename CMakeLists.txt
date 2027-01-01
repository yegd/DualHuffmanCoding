# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.16)
# Keep the public header usable without a CMake-generated include directory.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS include/dhc.h)
foreach(part MAJOR MINOR PATCH)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/dhc.h" version_line
         REGEX "^#define DHC_VERSION_${part} [0-9]+$")
    string(REGEX MATCH "[0-9]+$" dhc_${part} "${version_line}")
endforeach()
project(dhc VERSION "${dhc_MAJOR}.${dhc_MINOR}.${dhc_PATCH}" LANGUAGES C)

include(TestBigEndian)
test_big_endian(DHC_BIG_ENDIAN)
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR DHC_BIG_ENDIAN)
    message(FATAL_ERROR "DHC requires a 64-bit little-endian target")
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(DHC_TOP_LEVEL ON)
else()
    set(DHC_TOP_LEVEL OFF)
endif()

option(DHC_BUILD_CLI "Build the dhc command line tool" ${DHC_TOP_LEVEL})
option(DHC_BUILD_TESTS "Build DHC tests" ${DHC_TOP_LEVEL})
option(DHC_BUILD_EXAMPLES "Build the file and block API examples" OFF)
option(DHC_ENABLE_PROFILING "Collect detailed codec phase timings" OFF)
option(DHC_ENABLE_MSVC_BMI2 "Build the MSVC x64 four-stream decoder with BMI2 runtime dispatch" OFF)
option(DHC_ENABLE_X86_OPT "Optimize DHC for the build CPU (x86-64, BMI2, AVX2, GCC 13+)" OFF)

set(DHC_DEFAULT_BLOCK_LOG2 "" CACHE STRING "Encoder block size exponent (12 or 17..29, default 17)")
if(NOT "${DHC_DEFAULT_BLOCK_LOG2}" STREQUAL "" AND
   NOT "${DHC_DEFAULT_BLOCK_LOG2}" MATCHES "^(12|1[7-9]|2[0-9])$")
    message(FATAL_ERROR "DHC_DEFAULT_BLOCK_LOG2 must be 12 (4 KiB pages) or an integer from 17 to 29")
endif()

# Leave empty options to the library and CLI headers.
function(dhc_limit_option name minimum maximum description)
    set(${name} "" CACHE STRING "${description}")
    if(NOT "${${name}}" STREQUAL "" AND
       (NOT "${${name}}" MATCHES "^(0|[1-9][0-9]*)$" OR
        "${${name}}" LESS ${minimum} OR "${${name}}" GREATER ${maximum}))
        message(FATAL_ERROR "Expected an integer from ${minimum} to ${maximum} for ${name}")
    endif()
endfunction()

# v0 has a 32-bit block count. Each block fits 512 MiB in at least two bytes.
math(EXPR dhc_max_output_mib "4294967295 * 512")
math(EXPR dhc_max_ratio "(512 << 20) / 2")
dhc_limit_option(DHC_DECODE_MAX_OUTPUT_MIB 1 ${dhc_max_output_mib} "Maximum decoded file size in MiB")
dhc_limit_option(DHC_DECODE_MAX_BLOCKS 1 4294967295 "Maximum block count per decoded file")
dhc_limit_option(DHC_DECODE_MAX_RATIO 0 ${dhc_max_ratio} "Maximum output/archive byte ratio (0 disables)")
dhc_limit_option(DHC_MEMORY_LIMIT_MIB 1 1048576 "Per-call codec, buffer and index budget in MiB")
dhc_limit_option(DHC_PROB_MAX_MIB 1 1048576 "CLI prob sample limit in MiB")

find_package(Threads REQUIRED)
include(GNUInstallDirs)

function(dhc_configure_target target)
    target_compile_features(${target} PRIVATE c_std_11)
    set_target_properties(${target} PROPERTIES C_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W4)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
    if(NOT WIN32)
        target_compile_definitions(${target} PRIVATE _FILE_OFFSET_BITS=64 _POSIX_C_SOURCE=200809L)
    endif()
endfunction()

add_library(dhc STATIC
    src/lib/dhc.c
    src/lib/dhc_block.c
    src/lib/dhc_block_model.c
    src/lib/dhc_file.c
    src/lib/dhc_stream.c
    src/lib/common/dhc_arena.c
    src/lib/common/dhc_async_io.c
    src/lib/common/dhc_profile.c
    src/lib/common/dhc_util.c
    src/lib/core/dhc_model.c
    src/lib/core/dhc_compress.c
    src/lib/core/dhc_decode_engine.c
    src/lib/core/dhc_decompress.c
    src/lib/core/dhc_encode_engine.c
    src/lib/core/dhc_subchannel.c
    src/lib/core/dhc_tree.c
    src/lib/format/dhc_block_format.c
    src/lib/format/dhc_file_format.c
    src/lib/format/dhc_frequency.c
    src/lib/format/dhc_stream_sizes.c
)
add_library(dhc::dhc ALIAS dhc)
dhc_configure_target(dhc)
target_include_directories(dhc
    PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
           $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE src/lib src/lib/common src/lib/core src/lib/format
)
target_include_directories(dhc SYSTEM PRIVATE third_party)
target_link_libraries(dhc PRIVATE Threads::Threads)
if(DHC_ENABLE_MSVC_BMI2)
    if(NOT CMAKE_C_COMPILER_ID STREQUAL "MSVC" OR NOT MSVC_C_ARCHITECTURE_ID STREQUAL "x64")
        message(FATAL_ERROR "DHC_ENABLE_MSVC_BMI2 requires the MSVC x64 toolchain and MASM")
    endif()
    enable_language(ASM_MASM)
    add_library(dhc_msvc_asm OBJECT src/lib/core/dhc_decode_msvc.asm)
    target_sources(dhc PRIVATE $<TARGET_OBJECTS:dhc_msvc_asm>)
    target_compile_definitions(dhc PRIVATE DHC_ENABLE_MSVC_BMI2)
endif()
if(DHC_DEFAULT_BLOCK_LOG2)
    target_compile_definitions(dhc PUBLIC DHC_DEFAULT_BLOCK_LOG2=${DHC_DEFAULT_BLOCK_LOG2})
endif()
function(dhc_apply_limits target)
    foreach(limit DHC_DECODE_MAX_OUTPUT_MIB DHC_DECODE_MAX_BLOCKS DHC_DECODE_MAX_RATIO DHC_MEMORY_LIMIT_MIB)
        if(NOT "${${limit}}" STREQUAL "")
            target_compile_definitions(${target} PRIVATE ${limit}=${${limit}})
        endif()
    endforeach()
endfunction()
dhc_apply_limits(dhc)
if(UNIX)
    target_link_libraries(dhc PRIVATE m)
endif()
if(DHC_ENABLE_X86_OPT)
    if(NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" OR
       CMAKE_C_COMPILER_VERSION VERSION_LESS 13 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "DHC_ENABLE_X86_OPT requires 64-bit x86 GCC 13 or newer")
    endif()
    include(CheckCSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state()
    set(CMAKE_REQUIRED_FLAGS "-march=native")
    check_c_source_compiles("
        #if !defined(__x86_64__) || !defined(__BMI2__) || !defined(__AVX2__)
        #error DHC requires x86-64, BMI2 and AVX2
        #endif
        int main(void) { return 0; }
    " DHC_NATIVE_X86_SUPPORTED)
    cmake_pop_check_state()
    if(NOT DHC_NATIVE_X86_SUPPORTED)
        message(FATAL_ERROR "DHC_ENABLE_X86_OPT requires x86-64 with BMI2 and AVX2. Disable it for a portable build.")
    endif()
    # The lookup tests compile the decoder directly and need the same flags.
    function(dhc_enable_x86_optimizations target)
        target_compile_definitions(${target} PRIVATE DHC_ENABLE_X86_OPT)
        target_compile_options(${target} PRIVATE -march=native -masm=att)
    endfunction()
    dhc_enable_x86_optimizations(dhc)
endif()
if(DHC_ENABLE_PROFILING)
    target_compile_definitions(dhc PRIVATE DHC_ENABLE_PROFILING)
endif()

if(DHC_BUILD_CLI)
    add_executable(dhc_cli src/cli/dhc_main.c src/cli/dhc_bench.c src/cli/dhc_silesia.c)
    set_target_properties(dhc_cli PROPERTIES OUTPUT_NAME dhc)
    dhc_configure_target(dhc_cli)
    dhc_apply_limits(dhc_cli)
    if(DHC_PROB_MAX_MIB)
        target_compile_definitions(dhc_cli PRIVATE DHC_PROB_MAX_MIB=${DHC_PROB_MAX_MIB})
    endif()
    target_include_directories(dhc_cli PRIVATE src/lib src/lib/common src/lib/core src/lib/format)
    target_link_libraries(dhc_cli PRIVATE dhc::dhc)
    if(DHC_ENABLE_PROFILING)
        target_compile_definitions(dhc_cli PRIVATE DHC_ENABLE_PROFILING)
    endif()
endif()

if(DHC_BUILD_EXAMPLES)
    add_executable(dhc_example examples/roundtrip.c)
    dhc_configure_target(dhc_example)
    target_link_libraries(dhc_example PRIVATE dhc::dhc)
    add_executable(dhc_model_example examples/block_model.c)
    dhc_configure_target(dhc_model_example)
    target_link_libraries(dhc_model_example PRIVATE dhc::dhc)
    add_executable(dhc_block_example examples/block_roundtrip.c)
    dhc_configure_target(dhc_block_example)
    target_link_libraries(dhc_block_example PRIVATE dhc::dhc)
endif()

if(DHC_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(DHC_TOP_LEVEL)
    include(CMakePackageConfigHelpers)
    set(dhc_config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/dhc")
    install(TARGETS dhc EXPORT dhcTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(EXPORT dhcTargets NAMESPACE dhc:: DESTINATION "${dhc_config_dir}")
    configure_package_config_file(cmake/dhcConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/dhcConfig.cmake" INSTALL_DESTINATION "${dhc_config_dir}")
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/dhcConfigVersion.cmake"
        COMPATIBILITY SameMinorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/dhcConfig.cmake"
                  "${CMAKE_CURRENT_BINARY_DIR}/dhcConfigVersion.cmake"
            DESTINATION "${dhc_config_dir}")
    # Direct users of the installed header must see the same default as dhc::dhc.
    set(dhc_header "${CMAKE_CURRENT_SOURCE_DIR}/include/dhc.h")
    if(DHC_DEFAULT_BLOCK_LOG2)
        file(READ "${dhc_header}" contents)
        string(REGEX REPLACE "#define DHC_DEFAULT_BLOCK_LOG2 [0-9]+"
               "#define DHC_DEFAULT_BLOCK_LOG2 ${DHC_DEFAULT_BLOCK_LOG2}" contents "${contents}")
        set(dhc_header "${CMAKE_CURRENT_BINARY_DIR}/dhc.h")
        file(WRITE "${dhc_header}" "${contents}")
    endif()
    install(FILES "${dhc_header}" include/dhc_block.h include/dhc_block_model.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    if(DHC_BUILD_CLI)
        install(TARGETS dhc_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
    install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
    if(MINGW)
        install(FILES third_party/mingw/COPYING.winpthreads third_party/mingw/COPYING.RUNTIME
                      third_party/mingw/COPYING3 DESTINATION "${CMAKE_INSTALL_DOCDIR}/third_party/mingw")
    endif()
    install(FILES third_party/zstd/LICENSE third_party/zstd/LICENSE.FSE
            DESTINATION ${CMAKE_INSTALL_DOCDIR}/third_party/zstd)
endif()
