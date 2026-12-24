# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
set(proof "$ENV{PIPELANG_NATIVE_TOOLCHAIN_PROOF}")
set(exchange "$ENV{PIPELANG_EXCHANGE_WORK}")
set(root "$ENV{PIPELANG_SETTINGS_PROOF}")
foreach(path proof exchange root)
    if(NOT IS_ABSOLUTE "${${path}}")
        message(FATAL_ERROR "Expected absolute settings input ${path}")
    endif()
endforeach()
if(EXISTS "${root}" OR IS_SYMLINK "${root}")
    message(FATAL_ERROR "Select a fresh settings proof directory")
endif()
file(READ "${exchange}/job.json" receipt)
string(JSON outcome GET "${receipt}" outcome)
if(NOT outcome STREQUAL "completed")
    message(FATAL_ERROR "Desktop builds require a completed package exchange")
endif()
file(MAKE_DIRECTORY "${root}")
file(COPY "${exchange}/settings/cache" "${exchange}/settings/pipelang.json"
    "${exchange}/settings/pipelang.lock.json" "${exchange}/settings/pipelang.host.json"
    DESTINATION "${root}")
execute_process(COMMAND "${proof}/build/containedexec/pipelang-contained" job
    --output "${root}/job" --estate "${root}" --timeout 600 --
    "${CMAKE_COMMAND}" "-DSDK=${proof}/sdk" "-DPROJECT=${root}"
    "-DEXAMPLE=${CMAKE_CURRENT_SOURCE_DIR}/examples/pipeview-settings"
    -P "${CMAKE_CURRENT_LIST_DIR}/settings-desktop.cmake" RESULT_VARIABLE result)
file(READ "${root}/job.output" report LIMIT 32768)
message(STATUS "${report}")
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Installed settings checks failed: ${result}")
endif()
