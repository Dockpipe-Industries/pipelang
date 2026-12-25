# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
set(launcher)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    # The fixed shadow address range can collide with randomized mappings.
    # Select a deterministic layout for these two test children alone.
    execute_process(COMMAND /usr/bin/uname -m OUTPUT_VARIABLE machine
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(launcher /usr/bin/setarch "${machine}" -R)
endif()
set(ENV{TSAN_OPTIONS} "halt_on_error=1:abort_on_error=0:exitcode=66")
foreach(name seeded publication)
    execute_process(COMMAND ${launcher} "${WORK}/${name}" WORKING_DIRECTORY "${WORK}"
        TIMEOUT 30 RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE log)
    file(WRITE "${WORK}/${name}.log" "${log}")
    if(name STREQUAL "seeded")
        if(NOT status STREQUAL "66" OR NOT log MATCHES "WARNING: ThreadSanitizer: data race")
            message(FATAL_ERROR "Expected seeded race diagnostic (${status}): ${log}")
        endif()
    elseif(NOT status STREQUAL "0" OR log MATCHES "ThreadSanitizer")
        message(FATAL_ERROR "Context publication failed under TSan (${status}): ${log}")
    endif()
endforeach()
file(WRITE "${WORK}/race.txt" "TSan seeded race and clean context publication\n")
