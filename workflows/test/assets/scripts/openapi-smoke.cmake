# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)

foreach(option IN ITEMS SOURCE PROOF SDK HOST_CXX)
    if(NOT IS_ABSOLUTE "${${option}}")
        message(FATAL_ERROR "${option} must select an absolute path")
    endif()
endforeach()
if(EXISTS "${PROOF}")
    message(FATAL_ERROR "The OpenAPI proof directory must be fresh")
endif()

function(run)
    execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

set(consumer "${PROOF}/consumer")
set(install "${PROOF}/installed")
set(exporter_build "${PROOF}/exporter")
set(consumer_build "${PROOF}/checked-consumer")

file(COPY "${SOURCE}/tests/openapi/consumer/" DESTINATION "${consumer}")
run("${CMAKE_COMMAND}" -S "${SOURCE}/tooling/openapi" -B "${exporter_build}"
    "-DCMAKE_CXX_COMPILER=${HOST_CXX}" -DCMAKE_BUILD_TYPE=Release
    "-DCMAKE_INSTALL_PREFIX=${install}" -DCMAKE_INSTALL_BINDIR=bin)
run("${CMAKE_COMMAND}" --build "${exporter_build}" --config Release --parallel 1)
run("${CMAKE_COMMAND}" --install "${exporter_build}" --config Release)
run("${CMAKE_COMMAND}" -S "${consumer}" -B "${consumer_build}" "-DCMAKE_PREFIX_PATH=${SDK}"
    "-DCMAKE_CXX_COMPILER=${HOST_CXX}" -DCMAKE_BUILD_TYPE=Release)
run("${CMAKE_COMMAND}" --build "${consumer_build}" --config Release --target widget-model_generate --parallel 1)

set(exporter "${install}/bin/pipelang-openapi")
if(WIN32)
    string(APPEND exporter ".exe")
endif()
set(arguments --contract "${consumer}/routes.json" --bindings "${consumer_build}/checked")
execute_process(COMMAND "${exporter}" ${arguments} OUTPUT_VARIABLE document COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${exporter}" ${arguments} OUTPUT_VARIABLE repeated COMMAND_ERROR_IS_FATAL ANY)
if(NOT document STREQUAL repeated)
    message(FATAL_ERROR "Repeated OpenAPI export changed bytes")
endif()
string(JSON version GET "${document}" openapi)
string(JSON operation GET "${document}" paths "/widgets/{id}" put operationId)
string(JSON security GET "${document}" components securitySchemes mutualTLS type)
string(JSON nullable GET "${document}" components schemas "Fixture.Widgets.WidgetDetails" properties note anyOf 1 type)
string(JSON path_count LENGTH "${document}" paths)
if(NOT version STREQUAL "3.1.1" OR NOT operation STREQUAL "UpdateWidget" OR NOT security STREQUAL "mutualTLS"
   OR NOT nullable STREQUAL "null" OR NOT path_count EQUAL 1)
    message(FATAL_ERROR "The generated API differs from the installed consumer contract")
endif()
file(WRITE "${PROOF}/openapi.json" "${document}")
