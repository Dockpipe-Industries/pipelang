# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)
if(NOT REQUEST OR NOT ACTION MATCHES "^(build|test)$")
    message(FATAL_ERROR "Native dependency execution requires a request and action")
endif()
function(check_request_file)
    if(NOT EXISTS "${REQUEST}" OR IS_DIRECTORY "${REQUEST}")
        message(FATAL_ERROR "Native dependency request missing. Reconfigure the consumer")
    endif()
    file(SHA256 "${REQUEST}" actual)
    if(NOT actual STREQUAL REQUEST_FILE_SHA256)
        message(FATAL_ERROR "Native dependency request changed. Reconfigure the consumer")
    endif()
endfunction()

function(check_resolver)
    _pipelang_resolver_digest("${LANGUAGE}" actual)
    if(NOT actual STREQUAL RESOLVER_SHA256)
        message(FATAL_ERROR "Native dependency resolver changed. Reconfigure the consumer")
    endif()
endfunction()

# Derive the receipt from the generated command's request location before
# reading the request. A stale or missing request cannot supply a path.
get_filename_component(request_directory "${REQUEST}" DIRECTORY)
get_filename_component(receipt_directory "${request_directory}" DIRECTORY)
get_filename_component(request_key "${request_directory}" NAME)
string(LENGTH "${request_key}" key_length)
if(NOT IS_ABSOLUTE "${REQUEST}" OR
        NOT "${REQUEST}" STREQUAL "${request_directory}/request.cmake" OR
        NOT receipt_directory MATCHES "/native-dependencies/[A-Za-z][A-Za-z0-9_]*$" OR
        NOT key_length EQUAL 64 OR NOT request_key MATCHES "^[0-9a-f]+$" OR
        IS_SYMLINK "${receipt_directory}" OR IS_SYMLINK "${request_directory}")
    message(FATAL_ERROR "Native dependency request path mismatch. Reconfigure the consumer")
endif()
if(ACTION STREQUAL "build")
    set(previous_receipt "${receipt_directory}/build-receipt.json")
    file(REMOVE "${previous_receipt}")
    if(EXISTS "${previous_receipt}" OR IS_SYMLINK "${previous_receipt}")
        message(FATAL_ERROR "Cannot invalidate native dependency build receipt")
    endif()
endif()
check_request_file()
include("${REQUEST}")
if(NOT request_directory STREQUAL "${receipt_directory}/${REQUEST_SHA256}" OR
        NOT BUILD_DIRECTORY STREQUAL request_directory OR
        NOT BUILD_RECEIPT STREQUAL "${receipt_directory}/build-receipt.json")
    message(FATAL_ERROR "Native dependency request directory mismatch. Reconfigure the consumer")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/NativeDependency.cmake")
check_resolver()
include("${CMAKE_CURRENT_LIST_DIR}/VerifyInputs.cmake")
pipelang_verify_native_inputs()
file(MAKE_DIRECTORY "${BUILD_DIRECTORY}/home")
function(pipelang_execute)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        --unset=RUSTC_WRAPPER --unset=RUSTC_WORKSPACE_WRAPPER --unset=CARGO_ENCODED_RUSTFLAGS
        --unset=GOFLAGS --unset=GOWORK --unset=RUSTFLAGS
        "PATH=${tool_path}" ${ARGN}
        WORKING_DIRECTORY "${SOURCE_DIRECTORY}" RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${LANGUAGE} native dependency ${ACTION} failed: ${status}")
    endif()
endfunction()
include("${CMAKE_CURRENT_LIST_DIR}/${LANGUAGE}.cmake")
# Build tools must not rewrite the admitted inputs, even after successful execution.
check_request_file()
check_resolver()
pipelang_verify_native_inputs()
if(ACTION STREQUAL "build")
    if(NOT EXISTS "${RESOLVED_ARTIFACT}" OR IS_DIRECTORY "${RESOLVED_ARTIFACT}")
        message(FATAL_ERROR "Native dependency did not produce its declared artifact")
    endif()
    include("${CMAKE_CURRENT_LIST_DIR}/VerifyArtifact.cmake")
    pipelang_check_native_artifact("${RESOLVED_ARTIFACT}" "${LANGUAGE}")
    file(SHA256 "${RESOLVED_ARTIFACT}" artifact_hash)
    file(WRITE "${BUILD_RECEIPT}"
        "{\n  \"schema\": 1,\n  \"request_sha256\": \"${REQUEST_SHA256}\",\n  \"language\": \"${LANGUAGE}\",\n  \"target\": \"${target_triple}\",\n  \"toolchain_sha256\": \"${TOOLCHAIN_SHA256}\",\n  \"manifest_sha256\": \"${MANIFEST_SHA256}\",\n  \"lock_sha256\": \"${LOCK_SHA256}\",\n  \"artifact_sha256\": \"${artifact_hash}\"\n}\n")
endif()
