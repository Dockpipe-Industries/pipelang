# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
function(expect_override_refusal diagnostic)
    file(SHA256 "${receipt}" previous)
    execute_process(COMMAND ${developer} "${cli}" package ${install} --local --offline
        WORKING_DIRECTORY "${work}" TIMEOUT 120 RESULT_VARIABLE status
        ERROR_VARIABLE errors OUTPUT_VARIABLE errors)
    file(SHA256 "${receipt}" after)
    string(FIND "${errors}" "${diagnostic}" found)
    if(NOT status MATCHES "^[1-9][0-9]*$" OR found EQUAL -1 OR NOT after STREQUAL previous)
        message(FATAL_ERROR "Expected ${diagnostic} and an unchanged restore receipt: ${status} ${errors}")
    endif()
endfunction()

# Use the signed registry fixture and verified installed toolchain from check_registry.
function(check_overrides)
    set(source "${work}/editable library")
    set(selection "${consumer}/pipelang.local.json")
    set(local "${consumer}/.pipelang/local")
    set(receipt "${local}/restore/install.receipt.json")
    set(program "${local}/bin/consumer${suffix}")
    file(SHA256 "${consumer}/pipelang.json" original)
    file(SHA256 "${consumer}/.pipelang/references.json" pinned)
    expect_package_failure("cannot overlap local development state" install --offline
        --project-root "${consumer}" --cache "${local}/cache")
    if(EXISTS "${local}")
        message(FATAL_ERROR "Rejected cache created local development state")
    endif()

    file(MAKE_DIRECTORY "${source}")
    run_checked("${cli}" package init Example --project-root "${source}" --version 1.0.0
        --registry local --author Team --license MIT --repository https://example.org/example)

    file(WRITE "${selection}" [[{
        "protocol": "pipelang.packages.local.v1",
        "overrides": [
            {"identity":"Example@1.0.0","publisher":"team","path":"../editable library"}
        ]
    }]])
    file(READ "${fixture}/Api.pipe" api)
    file(WRITE "${source}/src/Api.pipe" "${api}")

    # Simulate a developer shell only for the child command under test.
    set(developer "${CMAKE_COMMAND}" -E env --unset=CI --unset=GITHUB_ACTIONS
        --unset=GITLAB_CI --unset=TF_BUILD --unset=BUILD_BUILDID --unset=JENKINS_URL)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env CI=true "${cli}" package ${install} --local --offline
        RESULT_VARIABLE status ERROR_VARIABLE diagnostic TIMEOUT 120)
    if(status STREQUAL "0" OR NOT diagnostic MATCHES "package.local_forbidden_in_ci" OR EXISTS "${receipt}")
        message(FATAL_ERROR "Local activation in CI was not refused: ${status} ${diagnostic}")
    endif()
    run_checked(${developer} "${cli}" package ${install} --local --offline)

    file(READ "${selection}" selected)
    create_directory_redirect("${work}/linked library" "${source}")
    string(REPLACE "../editable library" "../linked library" linked "${selected}")
    file(WRITE "${selection}" "${linked}")
    expect_override_refusal(package.invalid_local_path)

    # Even case-insensitive volumes must distinguish identities in the lock.
    string(REPLACE "Example@1.0.0" "example@1.0.0" alias "${selected}")
    file(WRITE "${selection}" "${alias}")
    expect_override_refusal(package.local_not_locked)
    file(WRITE "${selection}" "${selected}")
    if(NOT EXISTS "${source}/src/api.pipe")
        file(COPY_FILE "${source}/src/Api.pipe" "${source}/src/api.pipe")
        expect_override_refusal(package.duplicate_source)
        file(REMOVE "${source}/src/api.pipe")
    endif()

    set(build "${cli}" build --project-root "${consumer}" --cache "${cache}" --offline
        --project-entry Consumer.pipe --entry Consumer.Program.Run ${application_tools})
    foreach(version IN ITEMS 2 3)
        # A stale restore is output, never an authority for the next build.
        file(WRITE "${receipt}" "{}")
        string(REPLACE "return 1;" "return ${version};" edited "${api}")
        file(WRITE "${source}/src/Api.pipe" "${edited}")
        if(CMAKE_HOST_WIN32 AND version EQUAL 3)
            # Simulate interruption after moving the previous complete snapshot.
            file(RENAME "${local}/restore" "${local}/previous")
        endif()
        run_checked(${developer} ${build} --local --output "${program}")
        file(READ "${receipt}" provenance)
        string(JSON identity GET "${provenance}" overrides 0 identity)
        string(JSON locked GET "${provenance}" overrides 0 locked_descriptor_sha256)
        string(JSON snapshot GET "${provenance}" overrides 0 local_descriptor_sha256)
        file(SHA256 "${local}/restore/sources/Example/library.json" local_hash)
        if(NOT identity STREQUAL "Example@1.0.0" OR NOT locked STREQUAL descriptor OR
            NOT snapshot STREQUAL local_hash OR snapshot STREQUAL locked OR EXISTS "${local}/previous")
            message(FATAL_ERROR "Incorrect local package receipt: ${provenance}")
        endif()
        math(EXPR value "${version} - 1")
        execute_process(COMMAND "${program}" OUTPUT_VARIABLE output TIMEOUT 10 COMMAND_ERROR_IS_FATAL ANY)
        if(NOT output STREQUAL "${value}\n")
            message(FATAL_ERROR "Expected local result ${value}, received ${output}")
        endif()
    endforeach()

    file(SHA256 "${consumer}/.pipelang/references.json" after)
    file(SHA256 "${consumer}/pipelang.lock.json" locked_after)
    file(SHA256 "${cache}/local/blobs/${blob}" cached)
    file(SHA256 "${cache}/local/sources-v1/${descriptor}/src/Api.pipe" materialized)
    if(NOT after STREQUAL pinned OR NOT locked_after STREQUAL lock OR
       NOT cached STREQUAL blob OR NOT materialized STREQUAL blob)
        message(FATAL_ERROR "Local override changed ordinary references, lock or cache")
    endif()
    run_checked(${build} --output "${work}/pinned${suffix}")
    execute_process(COMMAND "${work}/pinned${suffix}" OUTPUT_VARIABLE output TIMEOUT 10 COMMAND_ERROR_IS_FATAL ANY)
    file(SHA256 "${consumer}/pipelang.json" after)
    if(NOT output STREQUAL "0\n" OR NOT after STREQUAL original)
        message(FATAL_ERROR "Ordinary build failed to preserve the reviewed release")
    endif()
    file(REMOVE "${selection}" "${program}" "${work}/pinned${suffix}")
    message(STATUS "Local install, offline edits and pinned rebuild passed on ${application_target}")
endfunction()
