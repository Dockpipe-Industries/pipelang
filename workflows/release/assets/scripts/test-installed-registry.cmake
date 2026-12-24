# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Included by the relocated application proof using its verified SDK and link inputs.
function(expect_package_failure reason)
    execute_process(COMMAND "${cli}" package ${ARGN} WORKING_DIRECTORY "${work}"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors TIMEOUT 120)
    if(status STREQUAL "0" OR NOT "${errors}${output}" MATCHES "${reason}")
        message(FATAL_ERROR "Expected ${reason}, got ${status}: ${errors}${output}")
    endif()
endfunction()

function(check_cache_lease)
    set(probe "${work}/lease-test")
    file(MAKE_DIRECTORY "${probe}/project")
    file(COPY "${consumer}/pipelang.json" "${consumer}/pipelang.lock.json" DESTINATION "${probe}/project")
    set(restore package install --offline --project-root "${probe}/project" --cache "${probe}/cache")
    file(RENAME "${cache}" "${probe}/cache")
    run_checked("${cli}" ${restore})
    if(CMAKE_HOST_WIN32)
        set(options -static -municode)
    endif()
    run_checked("${compiler}" -std=c++20 -Wall -Wextra -Werror "${fixture}/Lease.cpp"
        -o "${probe}/lease${suffix}" ${options})
    execute_process(COMMAND "${probe}/lease${suffix}" "${cli}" WORKING_DIRECTORY "${probe}"
        TIMEOUT 30 RESULT_VARIABLE status ERROR_VARIABLE error)
    if(NOT status STREQUAL "0" OR NOT error MATCHES "package directory is busy")
        message(FATAL_ERROR "Cache lease was not enforced: ${status} ${error}")
    endif()
    run_checked("${cli}" ${restore})
    file(RENAME "${probe}/cache" "${cache}")
    create_directory_redirect("${probe}/redirect" "${cache}")
    expect_package_failure("physical|expected a package directory|reparse"
        install --offline --project-root "${consumer}" --cache "${probe}/redirect")
endfunction()

# Sign the protocol bytes verbatim. A Windows text-mode write would insert
# a carriage return in the expiry field and change the signed inventory.
function(write_registry_index path inventory)
    set(catalog "index-v1 local 1 ${expires}\nExample@1.0.0 team ${expected} ${descriptor} - ${inventory}\n")
    file(CONFIGURE OUTPUT "${path}" CONTENT "${catalog}" @ONLY NEWLINE_STYLE LF)
    string(SHA256 expected_digest "${catalog}")
    file(SHA256 "${path}" actual_digest)
    if(NOT actual_digest STREQUAL expected_digest)
        message(FATAL_ERROR "Registry fixture changed the canonical catalog bytes")
    endif()
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/test-installed-overrides.cmake")

function(check_registry)
    set(registry "${work}/registry")
    set(consumer "${work}/café project")
    set(cache "${work}/private cache")
    set(fixture "${repo}/workflows/release/assets/registry")
    file(MAKE_DIRECTORY "${registry}/indexes" "${registry}/blobs" "${consumer}/src")
    file(COPY "${repo}/workflows/packages/assets/consumer/Consumer.pipe" DESTINATION "${consumer}/src")
    if(CMAKE_HOST_WIN32)
        # Git for Windows provides OpenSSL on the hosted images. Never select a PATH entry.
        find_program(openssl NAMES openssl.exe PATHS
            "$ENV{ProgramFiles}/Git/mingw64/bin" "$ENV{ProgramFiles}/Git/clangarm64/bin"
            "$ENV{ProgramFiles}/Git/usr/bin" "$ENV{ProgramFiles}/OpenSSL-Win64/bin"
            NO_DEFAULT_PATH REQUIRED)
        set(ENV{PIPELANG_PACKAGE_OPENSSL} "${openssl}")
    else()
        set(openssl /usr/bin/openssl)
    endif()
    set(report "${work}/capabilities.json")
    execute_process(COMMAND "${cli}" package capabilities OUTPUT_FILE "${report}"
        WORKING_DIRECTORY "${work}" COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${repo}/tooling/packages/libraries.json" references)
    string(JSON references SET "${references}" libraries 3 [[{"sdk_library":"PipeLang.Packages"}]])
    foreach(index RANGE 0 3)
        string(JSON references SET "${references}" libraries ${index} sdk_manifest_sha256 "\"${expected}\"")
    endforeach()
    file(WRITE "${work}/external.json" "${references}\n")
    run_checked("${cli}" build --project-root "${fixture}" --project-entry Registry.pipe --entry Fixture.Registry.Run
        --resource-budget "${repo}/tooling/packages/client/compiler-budget.json"
        --source-libraries "${work}/external.json" --sdk-prefix "${sdk}" --sdk-manifest "${manifest}"
        --sdk-manifest-sha256 "${expected}" ${application_tools} --output "${work}/fixture${suffix}")

    file(SHA256 "${fixture}/Api.pipe" blob)
    file(SIZE "${fixture}/Api.pipe" size)
    file(COPY_FILE "${fixture}/Api.pipe" "${registry}/blobs/${blob}")
    set(inventory "Api.pipe:${size}:${blob}")
    run_checked("${work}/fixture${suffix}" "${report}" "${application_target}" "${expected}" "${inventory}"
        "${work}/library.json")
    file(SHA256 "${work}/library.json" descriptor)
    run_checked("${openssl}" ecparam -name prime256v1 -genkey -noout -out "${work}/fixture.key")
    run_checked("${openssl}" pkey -in "${work}/fixture.key" -pubout -out "${consumer}/local.pem")
    string(TIMESTAMP now "%s" UTC)
    math(EXPR expires "${now} + 3600")
    write_registry_index("${work}/index" "${inventory}")
    file(SHA256 "${work}/index" pointer)
    set(index "${registry}/indexes/${pointer}")
    file(RENAME "${work}/index" "${index}")
    file(WRITE "${registry}/current" "${pointer}")
    file(WRITE "${consumer}/local.floor" "0")
    file(WRITE "${index}.sig" "invalid")
    set(add add Example@1.0.0 --publisher team --registry local --origin "${registry}" --project-root "${consumer}")
    expect_package_failure("invalid_signature|tool_failed openssl" ${add})
    run_checked("${openssl}" dgst -sha256 -sign "${work}/fixture.key" -out "${index}.sig" "${index}")
    # Create a second signed catalog with a case collision. The SDK must generate
    # the lock itself and reject the conflicting names before materializing either.
    set(collision "${work}/collision")
    file(MAKE_DIRECTORY "${collision}")
    file(COPY "${consumer}/local.pem" "${consumer}/local.floor" DESTINATION "${collision}")
    write_registry_index("${work}/conflicting" "${inventory},api.pipe:${size}:${blob}")
    file(SHA256 "${work}/conflicting" conflict)
    file(RENAME "${work}/conflicting" "${registry}/indexes/${conflict}")
    run_checked("${openssl}" dgst -sha256 -sign "${work}/fixture.key"
        -out "${registry}/indexes/${conflict}.sig" "${registry}/indexes/${conflict}")
    file(REMOVE "${work}/fixture.key")
    file(WRITE "${registry}/current" "${conflict}")
    run_checked("${cli}" package add Example@1.0.0 --publisher team --registry local
        --origin "${registry}" --project-root "${collision}")
    expect_package_failure("duplicate_source" install --project-root "${collision}"
        --cache "${work}/collision-cache" --origin "${registry}")
    file(WRITE "${registry}/current" "${pointer}")
    run_checked("${cli}" package ${add})
    set(update update --origin "${registry}" --project-root "${consumer}")
    file(WRITE "${consumer}/local.floor" "2")
    expect_package_failure("package.rollback" ${update})
    file(WRITE "${consumer}/local.floor" "1 ${pointer}")
    run_checked("${cli}" package ${update})
    file(SHA256 "${consumer}/pipelang.lock.json" lock)
    set(install install --project-root "${consumer}" --cache "${cache}")
    expect_package_failure("package.offline_miss" ${install} --offline)
    foreach(mode IN ITEMS cold warm offline)
        if(mode STREQUAL "offline")
            file(RENAME "${registry}" "${work}/disconnected")
            set(restore --offline)
        else()
            set(restore --origin "${registry}")
        endif()
        run_checked("${cli}" package ${install} ${restore})
        file(READ "${consumer}/.pipelang/install.receipt" receipt)
        if((mode STREQUAL "cold" AND NOT receipt MATCHES "^downloads=1\n") OR
            (NOT mode STREQUAL "cold" AND NOT receipt MATCHES "^downloads=0\n"))
            message(FATAL_ERROR "Unexpected ${mode} install receipt: ${receipt}")
        endif()
    endforeach()
    run_checked("${cli}" build --project-root "${consumer}" --cache "${cache}" --offline
        --project-entry Consumer.pipe --entry Consumer.Program.Run ${application_tools}
        --output "${work}/consumer${suffix}")
    # Ordinary integer entries print their result and exit successfully.
    # CMake normalizes Windows CRLF to LF in captured text.
    execute_process(COMMAND "${work}/consumer${suffix}" WORKING_DIRECTORY "${work}"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors TIMEOUT 10)
    if(NOT status STREQUAL "0" OR NOT output STREQUAL "0\n" OR NOT errors STREQUAL "")
        message(FATAL_ERROR "Unexpected installed package result (${status}): ${output}${errors}")
    endif()
    check_overrides()
    check_cache_lease()
    file(APPEND "${cache}/local/blobs/${blob}" "changed")
    expect_package_failure("package.corrupt_blob" ${install} --offline)
    file(SHA256 "${consumer}/pipelang.lock.json" after)
    if(NOT lock STREQUAL after)
        message(FATAL_ERROR "Restore changed the reviewed lock")
    endif()
    message(STATUS "Signed registry, warm and disconnected restore passed on ${application_target} (${expected})")
endfunction()
check_registry()
