# SPDX-License-Identifier: MIT
# The library and its exact-version consumer test read the same public header.
function(dhc_read_version header output)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${header}")
    foreach(part MAJOR MINOR PATCH)
        file(STRINGS "${header}" line REGEX "^#define DHC_VERSION_${part}([ \t]|$)")
        if(NOT line MATCHES "^#define DHC_VERSION_${part} (0|[1-9][0-9]*)$")
            message(FATAL_ERROR "Expected one numeric DHC_VERSION_${part} in ${header}")
        endif()
        set(version_${part} "${CMAKE_MATCH_1}")
    endforeach()
    # Keep the public major * 10000 + minor * 100 + patch encoding unambiguous.
    if(version_MINOR GREATER 99 OR version_PATCH GREATER 99)
        message(FATAL_ERROR "DHC minor and patch versions must each fit two decimal digits")
    endif()
    if(version_MAJOR GREATER 214748 OR
       (version_MAJOR EQUAL 214748 AND (version_MINOR GREATER 36 OR
        (version_MINOR EQUAL 36 AND version_PATCH GREATER 47))))
        message(FATAL_ERROR "DHC_VERSION_NUMBER must fit a signed 32-bit integer")
    endif()
    set(${output} "${version_MAJOR}.${version_MINOR}.${version_PATCH}" PARENT_SCOPE)
endfunction()
