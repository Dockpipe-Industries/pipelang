# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run against the restored lock and the SDK selected by the exchange job.
cmake_minimum_required(VERSION 3.21)
foreach(input SDK EXAMPLE PROJECT)
    if(NOT IS_ABSOLUTE "${${input}}" OR NOT IS_DIRECTORY "${${input}}")
        message(FATAL_ERROR "Expected a desktop settings directory for ${input}")
    endif()
endforeach()

set(source "${PROJECT}/desktop")
if(EXISTS "${source}")
    message(FATAL_ERROR "Select a fresh settings consumer directory")
endif()
file(MAKE_DIRECTORY "${source}")
foreach(input CMakeLists.txt Settings.pipe Settings.pview Settings.pxml WindowTest.sh)
    file(COPY_FILE "${EXAMPLE}/${input}" "${source}/${input}")
endforeach()
foreach(input pipelang.json pipelang.lock.json pipelang.host.json)
    file(COPY_FILE "${PROJECT}/${input}" "${source}/${input}")
endforeach()

function(run_desktop)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${source}"
        TIMEOUT 180 COMMAND_ERROR_IS_FATAL ANY)
endfunction()

foreach(backend native qt)
    foreach(format pview pxml)
        set(build "${PROJECT}/build-${backend}-${format}")
        run_desktop("${CMAKE_COMMAND}" -S "${source}" -B "${build}"
            "-DCMAKE_PREFIX_PATH=${SDK}" -DCMAKE_BUILD_TYPE=Release
            "-DPIPEKIT_CACHE=${PROJECT}/cache" "-DSETTINGS_BACKEND=${backend}"
            "-DSETTINGS_VIEW_FORMAT=${format}" -DPIPEVIEW_WAYLAND=OFF)
        run_desktop("${CMAKE_COMMAND}" --build "${build}" --parallel 1)
        if(backend STREQUAL "native")
            run_desktop("${CMAKE_CTEST_COMMAND}" --test-dir "${build}" --no-tests=error
                --output-on-failure -R "^SettingsInput-light$")
        endif()
        message(STATUS "Built installed ${backend} settings consumer from ${format}")
    endforeach()
endforeach()

# Reusing an output directory must never silently reuse a removed binding.
file(RENAME "${source}/pipelang.host.json" "${source}/saved-binding.json")
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build}" --target settings-window-bindings
    WORKING_DIRECTORY "${source}" TIMEOUT 60 RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE log)
if(NOT status MATCHES "^[1-9][0-9]*$" OR NOT log MATCHES "package[.]registry_or_sdk_mismatch")
    message(FATAL_ERROR "Expected rejection after removing the SDK binding: ${status} ${log}")
endif()
file(RENAME "${source}/saved-binding.json" "${source}/pipelang.host.json")
run_desktop("${CMAKE_COMMAND}" --build "${build}" --target settings-window-bindings)
message(STATUS "Verified settings binding removal and recovery")
