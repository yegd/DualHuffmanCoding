# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.16)
project(dhc_consumer LANGUAGES C CXX)

if(DHC_SOURCE_DIR)
    add_subdirectory("${DHC_SOURCE_DIR}" vendor/dhc)
else()
    find_package(dhc 0.0.0 EXACT CONFIG REQUIRED)
endif()

# Keep generated object paths inside this build even when the source path contains Unicode.
configure_file(../../examples/roundtrip.c roundtrip.c COPYONLY)
add_executable(consumer_c "${CMAKE_CURRENT_BINARY_DIR}/roundtrip.c")
configure_file(../../examples/block_model.c block_model.c COPYONLY)
add_executable(consumer_model "${CMAKE_CURRENT_BINARY_DIR}/block_model.c")
target_link_libraries(consumer_model PRIVATE dhc::dhc)
add_executable(consumer_cpp verify.cpp)
target_compile_features(consumer_cpp PRIVATE cxx_std_11)
target_link_libraries(consumer_c PRIVATE dhc::dhc)
target_link_libraries(consumer_cpp PRIVATE dhc::dhc)
if(MSVC)
    target_compile_options(consumer_c PRIVATE /utf-8)
    target_compile_options(consumer_model PRIVATE /utf-8)
    target_compile_options(consumer_cpp PRIVATE /utf-8)
endif()

enable_testing()
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/input.txt" "DHC downstream integration\n")
add_test(NAME consumer.c COMMAND consumer_c input.txt sample.dhc restored.txt)
add_test(NAME consumer.cpp COMMAND consumer_cpp)
add_test(NAME consumer.model COMMAND consumer_model)
set_tests_properties(consumer.cpp PROPERTIES DEPENDS consumer.c)
