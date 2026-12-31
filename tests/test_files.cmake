# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

function(run_command)
    execute_process(COMMAND "${DHC}" ${ARGN} RESULT_VARIABLE result)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "dhc ${ARGN} failed (${result})")
    endif()
endfunction()

file(WRITE "cli input.txt" "Some test data for DHC.\n")
file(WRITE "cli input.txt.dhc" "existing archive")
file(WRITE "cli input.txt.restored" "existing output")
run_command(bench "cli input.txt")
file(READ "cli input.txt.dhc" archive)
file(READ "cli input.txt.restored" restored)
if(NOT archive STREQUAL "existing archive" OR NOT restored STREQUAL "existing output")
    message(FATAL_ERROR "bench modified a neighboring file")
endif()

run_command(compress "cli input.txt" cli.dhc)
run_command(decompress cli.dhc "cli output.txt")
file(READ "cli output.txt" actual)
file(READ "cli input.txt" expected)
if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "CLI round trip mismatch")
endif()
# Exercise a long final component in an isolated directory.
file(MAKE_DIRECTORY "long-name")
if(NOT WIN32)
    string(REPEAT "a" 238 leaf)
    run_command(compress "cli input.txt" "long-name/${leaf}")
    run_command(decompress "long-name/${leaf}" "cli output.txt")
endif()
file(GLOB leftovers "cli*.dhc-tmp-*" "long-name/.dhc-tmp-*")
if(leftovers)
    message(FATAL_ERROR "Temporary output left behind")
endif()
