# SPDX-License-Identifier: MIT
# The library and its exact-version consumer test read the same public header.
function(dhc_read_version header output)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}")
    foreach(part MAJOR MINOR PATCH)
        file(STRINGS "${header}" line REGEX "^#define DHC_VERSION_${part} [0-9]+$")
        if(NOT line MATCHES "^#define DHC_VERSION_${part} ([0-9]+)$")
            message(FATAL_ERROR "Expected one numeric DHC_VERSION_${part} in ${header}")
        endif()
        set(version_${part} "${CMAKE_MATCH_1}")
    endforeach()
    set(${output} "${version_MAJOR}.${version_MINOR}.${version_PATCH}" PARENT_SCOPE)
endfunction()
