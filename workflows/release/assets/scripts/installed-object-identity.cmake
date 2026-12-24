# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
include("${CMAKE_CURRENT_LIST_DIR}/../../../check/assets/scripts/native-machine.cmake")

function(require_application_object object target inspector)
    if(target MATCHES "^windows-")
        # COFF objects start with the machine field and have no PE envelope.
        file(READ "${object}" machine LIMIT 2 HEX)
        if((target STREQUAL "windows-arm64" AND NOT machine STREQUAL "64aa") OR
           (target STREQUAL "windows-x64" AND NOT machine STREQUAL "6486") OR
           NOT target MATCHES "^windows-(x64|arm64)$")
            message(FATAL_ERROR "COFF machine ${machine} does not match ${target}")
        endif()
    else()
        require_native_machine("${object}" "${target}")
    endif()
    execute_process(COMMAND "${inspector}" -g "${object}" OUTPUT_VARIABLE symbols
        TIMEOUT 15 COMMAND_ERROR_IS_FATAL ANY)
    if(NOT symbols MATCHES "(^|\n)[0-9a-fA-F]+ [DRS] _?pipelang_native_v19_entry(\r?\n|$)")
        message(FATAL_ERROR "Missing defined native application entry in ${object}")
    endif()
endfunction()
