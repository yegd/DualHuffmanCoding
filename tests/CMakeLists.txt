# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

add_executable(dhc_test_api test_api.c)
dhc_configure_target(dhc_test_api)
target_link_libraries(dhc_test_api PRIVATE dhc::dhc)
target_compile_definitions(dhc_test_api PRIVATE DHC_TEST_VERSION="${PROJECT_VERSION}")
foreach(name empty raw rle mixed multi skew page-multi page-skew truncated bad-crc)
    configure_file(vectors/${name}.dhc vectors/${name}.dhc COPYONLY)
endforeach()

foreach(test roundtrip errors compatibility)
    add_test(NAME api.${test} COMMAND dhc_test_api ${test})
endforeach()
add_test(NAME format.golden COMMAND dhc_test_api golden)

add_executable(dhc_test_format test_format.c)
dhc_configure_target(dhc_test_format)
target_link_libraries(dhc_test_format PRIVATE dhc::dhc)
target_include_directories(dhc_test_format PRIVATE ../src/lib/common ../src/lib/format)
add_test(NAME format.fields COMMAND dhc_test_format)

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

add_executable(dhc_test_skew test_skew.c)
dhc_configure_target(dhc_test_skew)
target_include_directories(dhc_test_skew PRIVATE ../src/lib/common ../src/lib/core)
target_link_libraries(dhc_test_skew PRIVATE dhc::dhc)
add_test(NAME model.skew COMMAND dhc_test_skew)

if(TARGET dhc_cli)
    add_test(NAME cli.selftest COMMAND dhc_cli selftest)
    add_test(NAME cli.prob COMMAND dhc_cli prob 80 1)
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
    endif()
    add_test(NAME model.${test} COMMAND ${target})
endforeach()
target_compile_definitions(dhc_test_lookup_single PRIVATE DHC_BENCH_SINGLE_SYMBOL)

add_executable(dhc_test_pages test_pages.c)
dhc_configure_target(dhc_test_pages)
target_include_directories(dhc_test_pages PRIVATE ../src/lib/common ../src/lib/core ../src/lib/format)
target_link_libraries(dhc_test_pages PRIVATE dhc::dhc)
add_test(NAME codec.pages COMMAND dhc_test_pages)
