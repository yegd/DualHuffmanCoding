# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.16)
project(dhc_consumer LANGUAGES C CXX)

if(DHC_SOURCE_DIR)
    add_subdirectory("${DHC_SOURCE_DIR}" vendor/dhc)
else()
    include(../../cmake/dhcVersion.cmake)
    dhc_read_version("${CMAKE_CURRENT_SOURCE_DIR}/../../include/dhc.h" expected_version)
    if(DHC_TEST_PREFIX)
        # Never let a system installation mask a broken or missing SDK.
        unset(dhc_DIR CACHE)
        find_package(dhc "${expected_version}" EXACT CONFIG REQUIRED
                     PATHS "${DHC_TEST_PREFIX}" NO_DEFAULT_PATH)
    else()
        find_package(dhc "${expected_version}" EXACT CONFIG REQUIRED)
    endif()
endif()

# Each public header must work as the first and only include in either language.
# For an installed SDK, avoid compile definitions from dhc::dhc that could
# hide a stale default in the header used by non-CMake callers.
add_library(consumer_headers OBJECT)
target_compile_features(consumer_headers PRIVATE c_std_11 cxx_std_11)
set_target_properties(consumer_headers PROPERTIES C_EXTENSIONS OFF CXX_EXTENSIONS OFF)
if(DHC_SOURCE_DIR)
    target_link_libraries(consumer_headers PRIVATE dhc::dhc)
else()
    target_include_directories(consumer_headers PRIVATE
        "$<TARGET_PROPERTY:dhc::dhc,INTERFACE_INCLUDE_DIRECTORIES>")
endif()
foreach(header dhc dhc_block dhc_block_model)
    foreach(ext c cpp)
        set(probe "${CMAKE_CURRENT_BINARY_DIR}/check_${header}.${ext}")
        configure_file(header.in "${probe}" @ONLY)
        target_sources(consumer_headers PRIVATE "${probe}")
    endforeach()
endforeach()

# Keep generated object paths inside this build even when the source path contains Unicode.
configure_file(../../examples/roundtrip.c roundtrip.c COPYONLY)
add_executable(consumer_c "${CMAKE_CURRENT_BINARY_DIR}/roundtrip.c")
configure_file(../../examples/block_model.c block_model.c COPYONLY)
add_executable(consumer_model "${CMAKE_CURRENT_BINARY_DIR}/block_model.c")
target_link_libraries(consumer_model PRIVATE dhc::dhc)
add_executable(consumer_cpp verify.cpp)
find_package(Threads REQUIRED)
add_executable(consumer_parallel parallel.cpp)
target_compile_features(consumer_parallel PRIVATE cxx_std_11)
target_link_libraries(consumer_parallel PRIVATE dhc::dhc Threads::Threads)
target_compile_features(consumer_cpp PRIVATE cxx_std_11)
target_link_libraries(consumer_c PRIVATE dhc::dhc)
target_link_libraries(consumer_cpp PRIVATE dhc::dhc)
if(MSVC)
    target_compile_options(consumer_headers PRIVATE /utf-8)
    target_compile_options(consumer_c PRIVATE /utf-8)
    target_compile_options(consumer_model PRIVATE /utf-8)
    target_compile_options(consumer_cpp PRIVATE /utf-8)
    target_compile_options(consumer_parallel PRIVATE /utf-8)
endif()

enable_testing()
if(DHC_TEST_PREFIX AND NOT DHC_SOURCE_DIR)
    # Check the installed SDK even when the CLI was disabled.
    set(notices LICENSE THIRD_PARTY_NOTICES.md third_party/zstd/LICENSE third_party/zstd/LICENSE.FSE)
    if(MINGW)
        list(APPEND notices third_party/mingw/COPYING.winpthreads
             third_party/mingw/COPYING3 third_party/mingw/COPYING.RUNTIME)
    endif()
    foreach(notice IN LISTS notices)
        string(REPLACE "/" "." label "${notice}")
        add_test(NAME "license.${label}" COMMAND "${CMAKE_COMMAND}" -E compare_files
            "${CMAKE_CURRENT_SOURCE_DIR}/../../${notice}"
            "${DHC_TEST_PREFIX}/share/doc/dhc/${notice}")
    endforeach()
endif()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/input.txt" "DHC downstream integration\n")
add_test(NAME consumer.c COMMAND consumer_c input.txt sample.dhc restored.txt)
add_test(NAME consumer.cpp COMMAND consumer_cpp)
add_test(NAME consumer.parallel COMMAND consumer_parallel)
add_test(NAME consumer.model COMMAND consumer_model)
set_tests_properties(consumer.c PROPERTIES FIXTURES_SETUP archive)
set_tests_properties(consumer.cpp PROPERTIES FIXTURES_REQUIRED archive)
