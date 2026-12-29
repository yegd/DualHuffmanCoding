# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

execute_process(COMMAND "${DHC}" --version RESULT_VARIABLE result OUTPUT_VARIABLE output
                OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT result STREQUAL "0" OR NOT output STREQUAL "DHC ${VERSION} (format v0)")
    message(FATAL_ERROR "Unexpected version output ${output} (exit ${result})")
endif()

function(expect_usage)
    execute_process(COMMAND "${DHC}" ${ARGN} RESULT_VARIABLE code ERROR_VARIABLE diagnostic)
    if(NOT code STREQUAL "2" OR NOT diagnostic MATCHES "Usage")
        message(FATAL_ERROR "Expected usage error for ${ARGN}, got ${code}")
    endif()
endfunction()
expect_usage(prob nan 1)
expect_usage(prob 0)
expect_usage(prob 101)
expect_usage(prob80 -1)
expect_usage(prob80 1048577)
expect_usage(prob 80 0)
expect_usage(prob80 " -1")
expect_usage(silesia --unknown)
expect_usage(compress only-one-path)
