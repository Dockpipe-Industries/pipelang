# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/../../../.." REALPATH)
file(REAL_PATH "${sdk}" sdk)
file(TO_CMAKE_PATH "${compiler}" compiler)
file(TO_CMAKE_PATH "${work}" work)
if(EXISTS "${work}")
    message(FATAL_ERROR "Crypto qualification requires a fresh directory")
endif()
file(MAKE_DIRECTORY "${work}/consumer/src")
if(CMAKE_HOST_WIN32)
    set(suffix .exe)
endif()

function(run_checked)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${work}" TIMEOUT 120
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT status STREQUAL "0")
        message(FATAL_ERROR "Crypto consumer failed (${status}) ${output}${errors}")
    endif()
endfunction()

set(model "${sdk}/share/pipelang-model")
set(manifest "${model}/sdk-manifest.json")
set(runtime "${model}/native-application")
set(tool "${sdk}/bin/pipelang-sdk-tool${suffix}")
run_checked("${tool}" verify --prefix "${sdk}" --manifest "${manifest}" --sha256 "${expected}")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    # Reuse the link SDK staged from this exact installation for the registry
    # consumer. The CLI checks its manifest and each link input on every build.
    file(REAL_PATH "${work}/../package-consumer/link" link)
    file(SHA256 "${link}/link-sdk.json" link_digest)
    execute_process(COMMAND /usr/bin/uname -m OUTPUT_VARIABLE machine OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(machine STREQUAL "aarch64")
        set(application_target linux-arm64)
    elseif(machine STREQUAL "x86_64")
        set(application_target linux-x64)
    else()
        message(FATAL_ERROR "Unsupported Linux architecture")
    endif()
    if(NOT IS_ABSOLUTE "${llc}" OR NOT EXISTS "${llc}")
        message(FATAL_ERROR "Select the qualified LLVM compiler for the installed SDK")
    endif()
    set(application_tools --profile release --llc "${llc}" --linker /usr/bin/ld --target "${application_target}"
        --link-sdk "${link}" --link-sdk-sha256 "${link_digest}")
else()
    include("${repo}/sdk/pipeview/model/cmake/StageApplicationTools.cmake")
    stage_application_tools("${sdk}" "${compiler}" "${work}/link")
endif()

file(READ "${runtime}/crypto/receipt.json" receipt)
file(READ "${runtime}/crypto.json" dependencies)
file(SHA256 "${runtime}/crypto.json" pin)
string(JSON target GET "${receipt}" target)
string(JSON recorded GET "${receipt}" manifest_sha256)
string(JSON provider_pin GET "${receipt}" sources_sha256)
file(SHA256 "${repo}/src/native/third_party/tf-psa-crypto/SHA256SUMS" sources)
if(NOT target STREQUAL application_target OR NOT pin STREQUAL recorded OR NOT sources STREQUAL provider_pin)
    message(FATAL_ERROR "Unexpected installed crypto provider")
endif()

set(references [[{"protocol":"pipelang.source-library-references.v1","libraries":[]}]])
set(native [[{"sdk_library":"PipeLang.Native"}]])
string(JSON native SET "${native}" sdk_manifest_sha256 "\"${expected}\"")
string(JSON references SET "${references}" libraries 0 "${native}")
foreach(library IN ITEMS standalone comparison)
    set(path "${runtime}/crypto/${library}")
    file(SHA256 "${path}/library.json" digest)
    set(reference [[{"descriptor":"library.json"}]])
    string(JSON reference SET "${reference}" root "\"${path}\"")
    string(JSON reference SET "${reference}" sha256 "\"${digest}\"")
    string(JSON count LENGTH "${references}" libraries)
    string(JSON references SET "${references}" libraries ${count} "${reference}")
endforeach()
file(WRITE "${work}/references.json" "${references}\n")
file(COPY "${repo}/tests/crypto-standalone/Entry.pipe" "${repo}/tests/crypto-standalone/AsyncHash.pipe"
    "${repo}/tests/crypto-installed/AssetCheck.pipe"
    DESTINATION "${work}/consumer/src")
configure_file("${repo}/tests/crypto-comparison/Entry.pipe" "${work}/consumer/src/Comparison.pipe" COPYONLY)
file(WRITE "${work}/asset" "abc")

set(build "${sdk}/bin/pipelang${suffix}" build --project-root "${work}/consumer"
    --source-libraries "${work}/references.json" --sdk-prefix "${sdk}" --sdk-manifest "${manifest}"
    --sdk-manifest-sha256 "${expected}" ${application_tools})

# Retain each tested identity without keeping multiple copies of the static runtime.
function(record_consumer program)
    file(SHA256 "${program}" digest)
    get_filename_component(name "${program}" NAME)
    file(APPEND "${work}/qualified.sha256" "${digest}  ${name}\n")
endfunction()

function(check_entry source entry)
    set(program "${work}/${entry}${suffix}")
    run_checked(${build} --project-entry "${source}" --entry "${entry}" --output "${program}"
        --native-dependencies "${runtime}/crypto.json" --native-dependencies-sha256 "${pin}")
    execute_process(COMMAND "${program}" ${ARGN} WORKING_DIRECTORY "${work}" TIMEOUT 15
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT status STREQUAL "0" OR NOT output STREQUAL "0")
        message(FATAL_ERROR "${entry} failed (${status}): ${output}${errors}")
    else()
        record_consumer("${program}")
    endif()
    if(entry STREQUAL "CryptoProof.Entry.Cancel")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E echo ready
            COMMAND "${program}" --cancel-body-on-stdin
            WORKING_DIRECTORY "${work}" TIMEOUT 15 RESULTS_VARIABLE statuses
            OUTPUT_VARIABLE output ERROR_VARIABLE errors OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT statuses STREQUAL "0;0" OR NOT output STREQUAL "0")
            message(FATAL_ERROR "Pipe cancellation failed (${statuses}) ${output}${errors}")
        endif()
        foreach(delay IN ITEMS 0 60001 invalid)
            execute_process(COMMAND "${program}" "--cancel-body-after-ms=${delay}"
                WORKING_DIRECTORY "${work}" TIMEOUT 5 RESULT_VARIABLE rejected ERROR_VARIABLE diagnostic)
            if(NOT rejected STREQUAL "64" OR NOT diagnostic MATCHES "expected a body cancellation delay")
                message(FATAL_ERROR "Invalid cancellation delay accepted or misdiagnosed")
            endif()
        endforeach()
    endif()
    file(REMOVE "${program}")
endfunction()
check_entry(Entry.pipe CryptoProof.Entry.Run)
check_entry(AsyncHash.pipe CryptoProof.AsyncHash.Run)
check_entry(AsyncHash.pipe CryptoProof.AsyncHash.Cancel --cancel-body-after-suspension)
check_entry(Comparison.pipe ComparisonProof.Entry.Run)
check_entry(Comparison.pipe ComparisonProof.Entry.Cancel --cancel-body-after-suspension)
check_entry(Entry.pipe CryptoProof.Entry.Cancel --cancel-body-after-ms=100)
check_entry(AssetCheck.pipe CryptoProof.AssetCheck.Run "${work}/asset")
check_entry(AssetCheck.pipe CryptoProof.AssetCheck.Compare)

# Exercise synchronous ticket cancellation on all hosts with an actual shutdown
# notification. The shared driver isolates the Windows console and signals only
# its own child on POSIX. This branch never creates a listener.
set(streams "${work}/streams${suffix}")
run_checked(${build} --project-entry AssetCheck.pipe --entry CryptoProof.AssetCheck.CancelStreams
    --process-entry --native-dependencies "${runtime}/crypto.json"
    --native-dependencies-sha256 "${pin}" --output "${streams}")
if(CMAKE_HOST_WIN32)
    set(shutdown_options -static -lws2_32)
endif()
run_checked("${compiler}" -std=c++20 -Wall -Wextra -Werror "-I${sdk}/include"
    "${repo}/workflows/release/assets/application/Shutdown.cpp"
    -o "${work}/shutdown${suffix}" ${shutdown_options})
run_checked("${work}/shutdown${suffix}" --crypto "${streams}" "${work}/ready")
record_consumer("${streams}")
file(REMOVE "${streams}")

# Repin each deliberately malformed input so failures reach the intended check.
file(COPY "${runtime}/libpipelang_sdk_crypto.a" DESTINATION "${work}")
function(refuse descriptor reason)
    file(WRITE "${work}/invalid.json" "${descriptor}")
    file(SHA256 "${work}/invalid.json" digest)
    execute_process(COMMAND ${build} --project-entry Entry.pipe --entry CryptoProof.Entry.Run
        --native-dependencies "${work}/invalid.json" --native-dependencies-sha256 "${digest}"
        --output "${work}/invalid${suffix}" WORKING_DIRECTORY "${work}" TIMEOUT 120
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(status STREQUAL "0" OR EXISTS "${work}/invalid${suffix}" OR NOT "${errors}" MATCHES "${reason}")
        message(FATAL_ERROR "Expected ${reason}, got ${status} ${output}${errors}")
    endif()
endfunction()
string(JSON invalid SET "${dependencies}" target [["other-host"]])
refuse("${invalid}" "manifest target mismatch")
string(JSON invalid SET "${dependencies}" abi [["pipelang.native-dependency.v0"]])
refuse("${invalid}" "ABI signature mismatch")
file(APPEND "${work}/libpipelang_sdk_crypto.a" "changed")
refuse("${dependencies}" "archive checksum mismatch")
message(STATUS "Installed crypto passed ${target} SDK ${expected} provider ${pin}")
