# SPDX-License-Identifier: MIT
# Exercise future versions without changing the project's public header.
if(DEFINED INPUT_HEADER)
    include("${CMAKE_CURRENT_LIST_DIR}/../cmake/dhcVersion.cmake")
    dhc_read_version("${INPUT_HEADER}" actual)
    message("version=${actual}")
    return()
endif()

function(check_version major minor patch expected)
    set(path "${CMAKE_CURRENT_BINARY_DIR}/version-test.h")
    file(WRITE "${path}" "#define DHC_VERSION_MAJOR ${major}\n"
                       "#define DHC_VERSION_MINOR ${minor}\n"
                       "#define DHC_VERSION_PATCH ${patch}\n")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DINPUT_HEADER=${path}" -P "${CMAKE_CURRENT_LIST_FILE}"
                    RESULT_VARIABLE rc ERROR_VARIABLE output ERROR_STRIP_TRAILING_WHITESPACE)
    if(expected STREQUAL "invalid")
        if(rc STREQUAL "0" OR NOT output MATCHES "dhcVersion.cmake")
            message(FATAL_ERROR "Expected a version error for ${major}.${minor}.${patch} (${output})")
        endif()
    elseif(NOT rc STREQUAL "0" OR NOT output STREQUAL "version=${expected}")
        message(FATAL_ERROR "Expected ${expected}, got ${output}")
    endif()
endfunction()

check_version(0 0 0 "0.0.0")
check_version(1 2 34 "1.2.34")
check_version(0 01 0 invalid)
check_version(0 0 100 invalid)
check_version(1 100 0 invalid)
check_version(214748 36 47 "214748.36.47")
check_version(214748 36 48 invalid)
check_version(0 1 "1\n#define DHC_VERSION_PATCH 2" invalid)
