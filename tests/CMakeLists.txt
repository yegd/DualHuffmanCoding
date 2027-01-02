# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

add_test(NAME build.version COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/test_version.cmake")

add_executable(dhc_test_mutations fuzz/block.c)
dhc_configure_target(dhc_test_mutations)
target_compile_definitions(dhc_test_mutations PRIVATE DHC_MUTATION_TEST)
target_link_libraries(dhc_test_mutations PRIVATE dhc::dhc)
add_test(NAME api.block_mutations COMMAND dhc_test_mutations)

add_executable(dhc_test_capacity test_block_capacity.c)
dhc_configure_target(dhc_test_capacity)
target_link_libraries(dhc_test_capacity PRIVATE dhc::dhc)
add_test(NAME api.block_capacity COMMAND dhc_test_capacity)

add_executable(dhc_test_model test_block_model.c)
dhc_configure_target(dhc_test_model)
target_link_libraries(dhc_test_model PRIVATE dhc::dhc)
add_test(NAME api.block_model COMMAND dhc_test_model)

add_executable(dhc_test_block test_block.c)
dhc_configure_target(dhc_test_block)
target_link_libraries(dhc_test_block PRIVATE dhc::dhc)
add_test(NAME api.block COMMAND dhc_test_block)
if(TARGET dhc_model_example)
    add_test(NAME api.block_model_example COMMAND dhc_model_example)
endif()
if(TARGET dhc_block_example)
    add_test(NAME api.block_example COMMAND dhc_block_example)
endif()

add_executable(dhc_test_api test_api.c)
dhc_configure_target(dhc_test_api)
dhc_apply_limits(dhc_test_api)
target_include_directories(dhc_test_api PRIVATE ../src/lib/common)

target_link_libraries(dhc_test_api PRIVATE dhc::dhc)
target_compile_definitions(dhc_test_api PRIVATE DHC_TEST_VERSION="${PROJECT_VERSION}")
foreach(name empty raw rle mixed multi skew page-multi page-skew truncated bad-crc)
    configure_file(vectors/${name}.dhc vectors/${name}.dhc COPYONLY)
endforeach()

foreach(test roundtrip errors compatibility)
    add_test(NAME api.${test} COMMAND dhc_test_api ${test})
endforeach()
add_test(NAME format.golden COMMAND dhc_test_api golden)

add_executable(dhc_test_crc test_crc.c)
dhc_configure_target(dhc_test_crc)
target_include_directories(dhc_test_crc PRIVATE ../src/lib/common ../include)
target_include_directories(dhc_test_crc SYSTEM PRIVATE ../third_party)
add_test(NAME codec.crc32c COMMAND dhc_test_crc)

add_executable(dhc_test_portability test_portability.c)
dhc_configure_target(dhc_test_portability)
target_include_directories(dhc_test_portability PRIVATE ../src/lib/common)
target_include_directories(dhc_test_portability SYSTEM PRIVATE ../third_party)
target_link_libraries(dhc_test_portability PRIVATE dhc::dhc)
add_test(NAME codec.portability COMMAND dhc_test_portability)

add_executable(dhc_test_format test_format.c)
dhc_configure_target(dhc_test_format)
dhc_apply_limits(dhc_test_format)
target_link_libraries(dhc_test_format PRIVATE dhc::dhc)
target_include_directories(dhc_test_format SYSTEM PRIVATE ../third_party)
target_include_directories(dhc_test_format PRIVATE ../src/lib/common ../src/lib/format)
add_test(NAME format.fields COMMAND dhc_test_format)

# Compile the file pipeline with small budgets, sharing the normal format and codec.
add_executable(dhc_test_limits test_limits.c ../src/lib/dhc_stream.c)
dhc_configure_target(dhc_test_limits)
target_include_directories(dhc_test_limits PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
target_include_directories(dhc_test_limits SYSTEM PRIVATE ../third_party)
target_compile_definitions(dhc_test_limits PRIVATE DHC_DECODE_MAX_OUTPUT_MIB=1
    DHC_DECODE_MAX_BLOCKS=4 DHC_DECODE_MAX_RATIO=31 DHC_MEMORY_LIMIT_MIB=2)
target_link_libraries(dhc_test_limits PRIVATE dhc::dhc)
add_test(NAME api.limits COMMAND dhc_test_limits)

add_executable(dhc_test_variable test_limits.c ../src/lib/dhc_stream.c)
dhc_configure_target(dhc_test_variable)
target_include_directories(dhc_test_variable PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
target_include_directories(dhc_test_variable SYSTEM PRIVATE ../third_party)
target_compile_definitions(dhc_test_variable PRIVATE DHC_TEST_VARIABLE DHC_MEMORY_LIMIT_MIB=1)
target_link_libraries(dhc_test_variable PRIVATE dhc::dhc)
add_test(NAME api.variable_blocks COMMAND dhc_test_variable)

add_executable(dhc_test_bounds test_bounds.c)
dhc_configure_target(dhc_test_bounds)
target_include_directories(dhc_test_bounds PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
target_include_directories(dhc_test_bounds SYSTEM PRIVATE ../third_party)
target_link_libraries(dhc_test_bounds PRIVATE dhc::dhc)
add_test(NAME codec.bounds COMMAND dhc_test_bounds)

add_executable(dhc_test_workspace test_workspace.c)
dhc_configure_target(dhc_test_workspace)
target_include_directories(dhc_test_workspace PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
target_link_libraries(dhc_test_workspace PRIVATE dhc::dhc)
add_test(NAME codec.workspace COMMAND dhc_test_workspace)

foreach(test skew tree)
    set(target dhc_test_${test})
    add_executable(${target} test_${test}.c)
    dhc_configure_target(${target})
    target_include_directories(${target} PRIVATE ../src/lib/common ../src/lib/core)
    target_link_libraries(${target} PRIVATE dhc::dhc)
    add_test(NAME model.${test} COMMAND ${target})
endforeach()

if(TARGET dhc_cli)
    add_test(NAME cli.selftest COMMAND dhc_cli selftest)
    add_test(NAME cli.prob COMMAND dhc_cli prob80)
    # The deterministic prob80 stream exceeds 8x. The self-test text exceeds 1x.
    if(DHC_DECODE_MAX_RATIO AND DHC_DECODE_MAX_RATIO LESS 9)
        set_tests_properties(cli.prob PROPERTIES
            PASS_REGULAR_EXPRESSION "File exceeds a local size, block count or expansion limit")
    endif()
    if(DHC_DECODE_MAX_RATIO STREQUAL "1")
        set_tests_properties(cli.selftest PROPERTIES
            PASS_REGULAR_EXPRESSION "File exceeds a local size, block count or expansion limit")
    endif()
    foreach(test files options silesia)
        add_test(NAME cli.${test} COMMAND ${CMAKE_COMMAND}
            "-DDHC=$<TARGET_FILE:dhc_cli>" "-DVERSION=${PROJECT_VERSION}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/test_${test}.cmake")
    endforeach()
endif()

# Exercise the actual table builder without making the packed layout public.
foreach(test lookup lookup_single)
    set(target dhc_test_${test})
    add_executable(${target} test_lookup.c)
    dhc_configure_target(${target})
    target_include_directories(${target} PRIVATE ../src/lib/common ../src/lib/core
                                                  ../src/lib/format)
    target_include_directories(${target} SYSTEM PRIVATE ../third_party)
    target_link_libraries(${target} PRIVATE dhc::dhc)
    if(DHC_ENABLE_X86_OPT)
        dhc_enable_x86_optimizations(${target})
    elseif(DHC_ENABLE_MSVC_BMI2)
        target_compile_definitions(${target} PRIVATE DHC_ENABLE_MSVC_BMI2)
    endif()
    add_test(NAME model.${test} COMMAND ${target})
endforeach()
target_compile_definitions(dhc_test_lookup_single PRIVATE DHC_BENCH_SINGLE_SYMBOL)

add_executable(dhc_test_pages test_pages.c)
dhc_configure_target(dhc_test_pages)
target_include_directories(dhc_test_pages PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
target_link_libraries(dhc_test_pages PRIVATE dhc::dhc)
add_test(NAME codec.pages COMMAND dhc_test_pages)

if(DHC_ENABLE_MSVC_BMI2)
    add_executable(dhc_test_msvc test_msvc.c)
    dhc_configure_target(dhc_test_msvc)
    target_compile_definitions(dhc_test_msvc PRIVATE DHC_ENABLE_MSVC_BMI2)
    target_include_directories(dhc_test_msvc PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
    target_include_directories(dhc_test_msvc SYSTEM PRIVATE ../third_party)
    target_link_libraries(dhc_test_msvc PRIVATE dhc::dhc)
    add_test(NAME codec.msvc_four_streams COMMAND dhc_test_msvc)
    set_tests_properties(codec.msvc_four_streams PROPERTIES SKIP_RETURN_CODE 77)
endif()
