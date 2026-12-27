# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
if(CMAKE_HOST_WIN32)
    # PowerShell supplies native drive paths. CMake re-parses generated
    # source lists and would interpret components such as \\a as escapes.
    file(TO_CMAKE_PATH "${WORK}" WORK)
    file(TO_CMAKE_PATH "${SDK}" SDK)
endif()
foreach(input IN ITEMS SDK WORK CXX)
    if(NOT IS_ABSOLUTE "${${input}}")
        message(FATAL_ERROR "Select an absolute ${input}")
    endif()
endforeach()
set(assets "${CMAKE_CURRENT_LIST_DIR}/..")
get_filename_component(repo "${assets}/../../.." ABSOLUTE)
set(model "${SDK}/share/pipelang-model")
set(runtime "${model}/native-application")
set(archive "${runtime}/libpipelang_native_app_runtime.a")
set(manifest "${model}/sdk-manifest.json")
file(SHA256 "${manifest}" actual)
if(NOT actual STREQUAL DIGEST OR EXISTS "${WORK}" OR IS_SYMLINK "${WORK}")
    message(FATAL_ERROR "Require the selected relocated SDK and a fresh proof directory")
endif()
file(MAKE_DIRECTORY "${WORK}")

function(run)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${WORK}" TIMEOUT 120 COMMAND_ERROR_IS_FATAL ANY)
endfunction()

set(flags -std=c++20 -Wall -Wextra -Werror "-I${SDK}/include")
set(extension .o)
set(libraries -pthread)
if(CMAKE_HOST_WIN32)
    set(suffix .exe)
    set(extension .obj)
    list(APPEND flags -static)
    set(libraries -lws2_32 -lshell32 -ladvapi32 -lntdll -lbcrypt -lcrypt32)
    if(ARCH STREQUAL "aarch64")
        set(triple aarch64-w64-windows-gnu)
    elseif(ARCH STREQUAL "x86_64")
        set(triple x86_64-w64-windows-gnu)
    else()
        message(FATAL_ERROR "Unsupported Windows architecture")
    endif()
elseif(CMAKE_HOST_APPLE)
    cmake_host_system_information(RESULT host_arch QUERY OS_PLATFORM)
    if(NOT host_arch MATCHES "^(arm64|x86_64)$")
        message(FATAL_ERROR "Unsupported Darwin architecture")
    endif()
    set(triple "${host_arch}-apple-macosx11.0.0")
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    if(NOT IS_ABSOLUTE "${LLC}" OR NOT EXISTS "${LLC}")
        message(FATAL_ERROR "Select the absolute Linux llc executable")
    endif()
    set(emitter "${LLC}")
    # Standalone runtime objects use absolute relocations on ELF.
    set(runtime_link -no-pie)
else()
    message(FATAL_ERROR "Unsupported installed consumer host")
endif()
set(objectc "${runtime}/pipelang-objectc${suffix}")
run("${SDK}/bin/pipelang-sdk-tool${suffix}" verify --prefix "${SDK}" --manifest "${manifest}" --sha256 "${DIGEST}")
if(DEFINED triple)
    file(TO_CMAKE_PATH "${CXX}" clang)
    set(emitter "${WORK}/clang-object-driver${suffix}")
    run("${CXX}" ${flags} "-DPARITY_CLANG=\"${clang}\"" "-DPARITY_TRIPLE=\"${triple}\""
        "${assets}/ClangObjectDriver.cpp" -o "${emitter}")
endif()

function(build_consumer name entry)
    set(object "${WORK}/${name}${extension}")
    run("${objectc}" --runtime --profile release --target host --llc "${emitter}"
        --entry "${entry}" ${ARGN} --output "${object}")
    run("${CXX}" ${flags} ${runtime_link} "${object}" "${archive}" ${libraries} -o "${WORK}/${name}${suffix}")
endfunction()

file(COPY "${assets}/Interpolation.pipe" DESTINATION "${WORK}")
build_consumer(interpolation Portable.Interpolation.Entry.Run --source "${WORK}/Interpolation.pipe")
run("${WORK}/interpolation${suffix}" "雪")
file(READ "${WORK}/Interpolation.pipe" interpolation_source)
string(REPLACE [[${-7}]] [[${1.5}]] invalid_source "${interpolation_source}")
file(WRITE "${WORK}/Rejected.pipe" "${invalid_source}")
execute_process(COMMAND "${objectc}" --runtime --profile release --target host --llc "${emitter}"
    --entry Portable.Interpolation.Entry.Run --source "${WORK}/Rejected.pipe"
    --output "${WORK}/rejected${extension}" WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE status ERROR_VARIABLE diagnostic TIMEOUT 120)
if(status EQUAL 0 OR EXISTS "${WORK}/rejected${extension}" OR NOT diagnostic MATCHES "interpolation requires")
    message(FATAL_ERROR "Expected a checked interpolation diagnostic, received ${diagnostic}")
endif()

file(MAKE_DIRECTORY "${WORK}/blocked")
if(CMAKE_HOST_WIN32)
    # A junction is a reparse point and needs no symlink privilege.
    run("$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe"
        -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass
        -File "${CMAKE_CURRENT_LIST_DIR}/create-test-junction.ps1"
        -Link "${WORK}/redirected" -Destination "${WORK}/blocked")
else()
    file(CREATE_LINK blocked "${WORK}/redirected" SYMBOLIC)
endif()
file(COPY "${assets}/BoundedFiles.pipe" DESTINATION "${WORK}")
build_consumer(files Portable.Files.Entry.Run --source "${WORK}/BoundedFiles.pipe")
run("${WORK}/files${suffix}" "résumé file" blocked)
file(READ "${WORK}/résumé file" content)
file(GLOB stage "${WORK}/.pipelang-output-*")
if(NOT content STREQUAL "pipe" OR stage)
    message(FATAL_ERROR "File contents or staging cleanup failed")
endif()
# Private declarations for fault and cancellation probes only. All runtime
# definitions come from the verified installed archive.
set(private "-I${repo}/sdk/pipeview/model/native/src")
run("${CXX}" ${flags} "${private}" "${repo}/workflows/native.debug/assets/PortableFileRuntime.cpp"
    "${archive}" ${libraries} -o "${WORK}/file-probe${suffix}")
run("${WORK}/file-probe${suffix}")

file(MAKE_DIRECTORY "${WORK}/signing-project/src")
file(COPY "${assets}/Signing.pipe" DESTINATION "${WORK}/signing-project/src")
string(JSON signing_references SET
    [[{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Signing"}]}]]
    libraries 0 sdk_manifest_sha256 "\"${DIGEST}\"")
file(WRITE "${WORK}/signing.json" "${signing_references}")
build_consumer(signing Portable.Signing.Entry.Run
    --project-root "${WORK}/signing-project" --project-entry Signing.pipe
    --source-libraries "${WORK}/signing.json" --sdk-prefix "${SDK}"
    --sdk-manifest "${manifest}" --sdk-manifest-sha256 "${DIGEST}")
run("${WORK}/signing${suffix}")

set(tcp "${repo}/workflows/test/assets/tcp")
file(MAKE_DIRECTORY "${WORK}/network/src")
file(COPY "${tcp}/ByteLifetime.pipe" DESTINATION "${WORK}/network/src")
string(JSON references SET
    [[{"protocol":"pipelang.source-library-references.v1","libraries":[{"sdk_library":"PipeLang.Networking"}]}]]
    libraries 0 sdk_manifest_sha256 "\"${DIGEST}\"")
file(WRITE "${WORK}/libraries.json" "${references}")
build_consumer(networking NativeProof.ByteLifetime.Entry.Run
    --project-root "${WORK}/network" --project-entry ByteLifetime.pipe
    --source-libraries "${WORK}/libraries.json" --sdk-prefix "${SDK}"
    --sdk-manifest "${manifest}" --sdk-manifest-sha256 "${DIGEST}")
run("${WORK}/networking${suffix}" 0)
run("${CXX}" ${flags} "${private}" "${tcp}/PortableContracts.cpp" "${archive}" ${libraries}
    -o "${WORK}/tcp-probe${suffix}")
run("${WORK}/tcp-probe${suffix}" lifetime-input root-input)

include("${CMAKE_CURRENT_LIST_DIR}/verify-interop.cmake")

set(consumer_builds "")
set(probes signing files file-probe networking tcp-probe interop/debug interop/release
    interop/borrowed-debug interop/borrowed-release interop/operation-debug interop/operation-release
    interop/provider-debug/consumer interop/provider-release/consumer)
if(CMAKE_HOST_WIN32 OR CMAKE_HOST_APPLE)
    include("${CMAKE_CURRENT_LIST_DIR}/installed-shared-runtime.cmake")
    list(APPEND probes shared/files shared/networking)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/installed-encoding.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/installed-renderer.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/installed-networking.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/installed-object-identity.cmake")
file(READ "${runtime}/platform.json" platform)
string(JSON installed_machine GET "${platform}" target)
if(CMAKE_HOST_WIN32)
    get_filename_component(compiler_directory "${CXX}" DIRECTORY)
    set(inspector "${compiler_directory}/llvm-nm.exe")
else()
    set(inspector /usr/bin/nm)
endif()
foreach(program files networking peers-debug peers-release)
    require_application_object("${WORK}/${program}${extension}" "${installed_machine}" "${inspector}")
    require_native_machine("${WORK}/${program}${suffix}" "${installed_machine}")
endforeach()
include("${CMAKE_CURRENT_LIST_DIR}/installed-evaluation.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/installed-faults.cmake")
if(TEST_DEBUGGER)
    include("${CMAKE_CURRENT_LIST_DIR}/installed-debugger.cmake")
endif()
set(floating "${repo}/workflows/native.x87/assets")
foreach(profile debug release)
    set(name "hosted-observation-${profile}")
    set(object "${WORK}/${name}${extension}")
    run("${objectc}" --source "${floating}/HostedObservation.pipe"
        --entry NativeProof.HostedObservation.Session.Run --host-symbol portable_observation
        --llc "${emitter}" --profile "${profile}" --output "${object}")
    run("${CXX}" ${flags} ${runtime_link} -O2 -frounding-math -fno-fast-math -ffp-contract=off
        "${floating}/HostedObservation.cpp" "${object}" "${archive}" ${libraries}
        -o "${WORK}/${name}${suffix}")
    run("${WORK}/${name}${suffix}")
    list(APPEND probes "${name}")
endforeach()
if(CMAKE_HOST_WIN32)
    # This boundary uses the installed handle API independently of the
    # optional SDK crypto provider used by the full workspace consumer.
    set(workspace "${repo}/modules/workspace-io")
    run("${CXX}" ${flags} "-I${workspace}/include" "-I${workspace}/include/pipelang/workspace/primitives"
        "-I${workspace}/include/pipelang/workspace/repositories"
        "${workspace}/src/primitives/WorkspacePath.cpp" "${workspace}/src/repositories/RepositoryInspector.cpp"
        "${workspace}/tests/WindowsPathContract.cpp"
        "${archive}" ${libraries} -o "${WORK}/workspace-paths${suffix}")
    run("${WORK}/workspace-paths${suffix}" "${WORK}/checkout-parent" "${GIT}")
    list(APPEND probes workspace-paths)
endif()
set(scratch "${WORK}/ownership-scratch")
file(MAKE_DIRECTORY "${scratch}")
set(warmup "")
if(CMAKE_HOST_WIN32)
    set(warmup "${WORK}/ownership-warmup")
    # Keep both junction targets inside the proof and outside owned workspaces.
    foreach(directory IN ITEMS "${scratch}" "${warmup}")
        file(MAKE_DIRECTORY "${directory}/caller-owned")
        foreach(link linked-scratch outside-link)
            run("$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe"
                -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_LIST_DIR}/create-test-junction.ps1"
                -Link "${directory}/${link}" -Destination "${directory}/caller-owned")
        endforeach()
    endforeach()
    file(REAL_PATH "${warmup}" warmup)
else()
    file(CHMOD "${scratch}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif()
file(REAL_PATH "${scratch}" scratch)
run("${CXX}" ${flags} ${runtime_link} "-I${repo}/sdk/pipeview/model/native/src"
    "${repo}/workflows/native.debug/assets/WorkspaceOwnership.cpp" "${archive}" ${libraries}
    -o "${WORK}/workspace-ownership${suffix}")
run("${WORK}/workspace-ownership${suffix}" "${scratch}" ${warmup})
list(APPEND probes workspace-ownership)

run("${CXX}" ${flags} ${runtime_link}
    "${repo}/workflows/tls.stream/assets/handoff/ResolverRecovery.cpp" "${archive}" ${libraries}
    -o "${WORK}/resolver-recovery${suffix}")
run("${WORK}/resolver-recovery${suffix}")
list(APPEND probes resolver-recovery)
if(EXISTS "${runtime}/crypto.json" OR EXISTS "${runtime}/libpipelang_sdk_crypto.a" OR
        EXISTS "${runtime}/crypto/receipt.json")
    include("${CMAKE_CURRENT_LIST_DIR}/installed-workspace.cmake")
else()
    message(STATUS "SDK crypto unavailable. Installed workspace and stream qualification pending #340.")
endif()

# Each linked probe embeds a copy of the runtime. Keep the tested identities
# with the unit logs and release the disposable executables after success.
file(WRITE "${WORK}/qualified.sha256" "${DIGEST}  sdk-manifest.json\n")
foreach(program IN LISTS probes)
    file(SHA256 "${WORK}/${program}${suffix}" digest)
    file(APPEND "${WORK}/qualified.sha256" "${digest}  ${program}${suffix}\n")
    file(REMOVE "${WORK}/${program}${suffix}")
endforeach()
if(consumer_builds)
    file(REMOVE_RECURSE ${consumer_builds})
endif()
