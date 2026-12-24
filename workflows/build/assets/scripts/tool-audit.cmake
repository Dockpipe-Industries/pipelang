# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)

# Exercise the installed auditor on every producer. These traces are test
# inputs only. Actual syscall evidence is collected separately on Linux.
file(MAKE_DIRECTORY "${WORK}")
function(check_trace name contents diagnostic)
    set(trace "${WORK}/${name}.exec")
    set(receipt "${trace}.audit.json")
    file(WRITE "${trace}" "${contents}")
    execute_process(COMMAND "${TOOL}" audit-exec --trace "${trace}" --output "${receipt}"
        RESULT_VARIABLE status ERROR_VARIABLE error TIMEOUT 10)
    if(diagnostic)
        if(status STREQUAL "0" OR EXISTS "${receipt}" OR NOT error MATCHES "${diagnostic}")
            message(FATAL_ERROR "Expected ${name} to reject ${diagnostic}, got ${status} ${error}")
        endif()
        return()
    endif()
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Declared execution failed: ${error}")
    endif()
    file(READ "${receipt}" evidence)
    file(SHA256 "${trace}" expected)
    string(JSON actual GET "${evidence}" trace_sha256)
    string(JSON result GET "${evidence}" status)
    string(JSON count LENGTH "${evidence}" executables)
    if(NOT actual STREQUAL expected OR NOT result STREQUAL "passed" OR NOT count EQUAL 1)
        message(FATAL_ERROR "Incorrect declared execution receipt")
    endif()
endfunction()

file(TO_CMAKE_PATH "${TOOL}" executable)
set(allowed "execve(\"${executable}\", [], []) = 0\n")
check_trace(declared "${allowed}" "")
check_trace(empty "" "no executable identities")
foreach(tool IN ITEMS "go" "gofmt.exe" "python3.12" "python.exe")
    check_trace("${tool}" "${allowed}execve(\"/unlisted/${tool}\", [], []) = -1 ENOENT\n"
        "attempted a Go or Python executable")
endforeach()
