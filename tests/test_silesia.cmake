# 作者：叶国栋
# 单位：开源软件与实时系统教育部工程研究中心
# SPDX-License-Identifier: MIT

# Synthetic inputs test CLI file selection only. They are never performance samples.
set(root "${CMAKE_CURRENT_BINARY_DIR}/corpus test")
file(MAKE_DIRECTORY "${root}/partial" "${root}/empty" "${root}/full")
file(WRITE "${root}/partial/xml" "partial fixture")
foreach(file dickens mozilla mr nci ooffice osdb reymont samba sao webster xml x-ray)
    file(WRITE "${root}/full/${file}" "DHC smoke test ${file}")
endforeach()

function(check_corpus dir expected marker)
    execute_process(COMMAND "${DHC}" silesia "${root}/${dir}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT result STREQUAL "${expected}" OR NOT "${out}${err}" MATCHES "${marker}")
        message(FATAL_ERROR "Unexpected result for ${dir} (${result})\n${out}\n${err}")
    endif()
    if(expected AND out MATCHES "TOTAL")
        message(FATAL_ERROR "An incomplete test reported a total")
    endif()
endfunction()

check_corpus(empty 1 "INCOMPLETE 0/12" --allow-partial)
check_corpus(partial 1 "INCOMPLETE 1/12")
check_corpus(partial 0 "PARTIAL 1/12" --allow-partial)
check_corpus(full 0 "COMPLETE 12/12")
