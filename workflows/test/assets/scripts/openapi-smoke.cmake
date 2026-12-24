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
set(sdk_tool "${SDK}/bin/pipelang-sdk-tool")
if(WIN32)
    string(APPEND exporter ".exe")
    string(APPEND sdk_tool ".exe")
endif()
set(manifest "${SDK}/share/pipelang-model/sdk-manifest.json")
set(docs "${PROOF}/documentation.json")
file(SHA256 "${manifest}" manifest_hash)
run("${sdk_tool}" project-docs --sdk-prefix "${SDK}" --sdk-manifest "${manifest}"
    --sdk-manifest-sha256 "${manifest_hash}" --project-root "${consumer}" --entry WidgetApi.pipe
    --select Fixture.Widgets.WidgetApi --select Fixture.Widgets.Widget --select Fixture.Widgets.WidgetDetails
    --select Fixture.Widgets.WidgetError --select Fixture.Widgets.BaseApi --select Fixture.Widgets.InheritedApi
    --select Fixture.Widgets.OverridingApi --output "${docs}")

set(arguments --contract "${consumer}/routes.json" --bindings "${consumer_build}/checked" --docs "${docs}")
execute_process(COMMAND "${exporter}" ${arguments} OUTPUT_VARIABLE document COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${exporter}" ${arguments} OUTPUT_VARIABLE repeated COMMAND_ERROR_IS_FATAL ANY)
if(NOT document STREQUAL repeated)
    message(FATAL_ERROR "Repeated OpenAPI export changed bytes")
endif()

set(compiled_build "${PROOF}/compiled-consumer")
run("${CMAKE_COMMAND}" -S "${consumer}" -B "${compiled_build}" "-DCMAKE_PREFIX_PATH=${SDK}"
    "-DCMAKE_CXX_COMPILER=${HOST_CXX}" -DCMAKE_BUILD_TYPE=Release -DOPENAPI_COMPILED=ON)
run("${CMAKE_COMMAND}" --build "${compiled_build}" --config Release --target widget-model_generate --parallel 1)
execute_process(COMMAND "${exporter}" --contract "${consumer}/routes.json"
    --bindings "${compiled_build}/checked" --docs "${docs}"
    OUTPUT_VARIABLE compiled_document COMMAND_ERROR_IS_FATAL ANY)
if(NOT document STREQUAL compiled_document)
    message(FATAL_ERROR "Compiled and header-only model export produced different documents")
endif()

string(JSON version GET "${document}" openapi)
string(JSON operation GET "${document}" paths "/widgets/{id}" put operationId)
string(JSON security GET "${document}" components securitySchemes mutualTLS type)
string(JSON nullable GET "${document}" components schemas "Fixture.Widgets.WidgetDetails" properties note anyOf 1 type)
string(JSON path_count LENGTH "${document}" paths)
string(JSON summary GET "${document}" paths "/widgets/{id}" put summary)
string(JSON example GET "${document}" paths "/widgets/{id}" put requestBody content application/json example title)
if(NOT version STREQUAL "3.1.1" OR NOT operation STREQUAL "UpdateWidget" OR NOT security STREQUAL "mutualTLS"
   OR NOT nullable STREQUAL "null" OR NOT path_count EQUAL 1
   OR NOT summary STREQUAL "Replace the editable details of an existing widget."
   OR NOT example STREQUAL "Replacement widget")
    message(FATAL_ERROR "The generated API differs from the installed consumer contract")
endif()
file(WRITE "${PROOF}/openapi.json" "${document}")

# Compare the complete deterministic contract across installed SDKs, including
# examples, security declarations and inherited documentation.
file(READ "${SOURCE}/tests/openapi/expected.json" expected_document)
string(REPLACE "\r\n" "\n" document "${document}")
if(NOT document STREQUAL expected_document)
    message(FATAL_ERROR "OpenAPI export differs from the shared contract at ${PROOF}/openapi.json")
endif()
string(SHA256 document_hash "${document}")
message(STATUS "Normalized Widget API document SHA-256 ${document_hash}")

file(READ "${consumer}/routes.json" contract)
function(reject_contract reason value)
    string(JSON candidate SET "${contract}" routes 0 ${ARGN} "${value}")
    file(WRITE "${PROOF}/rejected.json" "${candidate}")
    execute_process(COMMAND "${exporter}" --contract "${PROOF}/rejected.json"
        --bindings "${consumer_build}/checked" --docs "${docs}" --output "${PROOF}/openapi.json"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 10)
    file(READ "${PROOF}/openapi.json" retained)
    if(NOT result STREQUAL "1" OR NOT error MATCHES "${reason}" OR NOT output STREQUAL ""
            OR NOT retained STREQUAL expected_document)
        message(FATAL_ERROR "OpenAPI refusal did not preserve the reviewed contract: ${result} ${error}")
    endif()
endfunction()

reject_contract("path parameter" false parameters 0 required)
reject_contract("only application/json" [["text/plain"]] body mediaType)
reject_contract("success schema differs" [["string"]] responses 200 type)
reject_contract("unsupported authentication" [["basic"]] security)
