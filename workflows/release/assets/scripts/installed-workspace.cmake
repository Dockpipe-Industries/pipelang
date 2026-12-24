# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Included only after verifying the relocated SDK and the application archive.
set(settings "-DCMAKE_CXX_COMPILER:FILEPATH=${CXX}" "-DCMAKE_PREFIX_PATH=${SDK}"
    "-DPIPELANG_CORE_MANIFEST_SHA256=${DIGEST}")
if(CMAKE_HOST_WIN32)
    list(APPEND settings -G Ninja "-DCMAKE_MAKE_PROGRAM:FILEPATH=${NINJA}"
        "-DCMAKE_RC_COMPILER:FILEPATH=${RC}" "-DCMAKE_EXE_LINKER_FLAGS=-static")
elseif(CMAKE_HOST_APPLE)
    # Resolve the developer tool once. The /usr/bin/git shim can spend the
    # repository inspection budget selecting Xcode on a fresh runner.
    execute_process(COMMAND /usr/bin/xcrun --find git
        OUTPUT_VARIABLE GIT OUTPUT_STRIP_TRAILING_WHITESPACE
        TIMEOUT 30 COMMAND_ERROR_IS_FATAL ANY)
else()
    set(GIT /usr/bin/git)
endif()
if(NOT IS_ABSOLUTE "${GIT}" OR NOT EXISTS "${GIT}")
    message(FATAL_ERROR "Select an installed Git executable for workspace qualification")
endif()

# Complete first-launch checks outside the bounded three-query inspection.
run("${GIT}" --version)

function(move_package name module)
    set(build "${WORK}/${name}-build")
    run("${CMAKE_COMMAND}" -S "${repo}/modules/${module}" -B "${build}" ${settings}
        "-DCMAKE_INSTALL_PREFIX=${WORK}/${name}-install" -DCMAKE_INSTALL_LIBDIR=lib ${ARGN})
    run("${CMAKE_COMMAND}" --build "${build}" --parallel 1)
    run("${CMAKE_COMMAND}" --install "${build}")
    file(RENAME "${WORK}/${name}-install" "${WORK}/${name}-moved")
endfunction()

move_package(workspace workspace-io -DPIPELANG_WORKSPACE_SDK_CRYPTO=ON -DPIPELANG_WORKSPACE_IO_TESTS=OFF)
set(source "${repo}/modules/workspace-io/tests/consumer")
set(prefix "${WORK}/workspace-moved/lib/cmake/PipeLangWorkspaceIo")
run("${CMAKE_COMMAND}" -S "${source}" -B workspace-consumer ${settings} "-DPipeLangWorkspaceIo_DIR=${prefix}")
run("${CMAKE_COMMAND}" --build workspace-consumer --parallel 1)
run("${WORK}/workspace-consumer/installed-consumer${suffix}")
# The same path is a junction on Windows and a symlink on POSIX. Its target
# contains a readable file so a missing fixture cannot produce a false pass.
file(WRITE "${WORK}/blocked/readable" "abc")
file(READ "${WORK}/redirected/readable" bytes)
if(NOT bytes STREQUAL "abc")
    message(FATAL_ERROR "Expected a readable redirected root")
endif()
run("${WORK}/workspace-consumer/portable-workspace${suffix}" "${WORK}/private" "${GIT}" "${WORK}/redirected")

move_package(streams file-streams -DPIPELANG_FILE_STREAMS_SDK_CRYPTO=TRUE)
set(package "${WORK}/streams-moved")
set(library "${package}/share/pipelang-file-streams/library")
file(SHA256 "${library}/library.json" descriptor)
file(SHA256 "${package}/share/pipelang-file-streams/sdk-manifest.json" streams_pin)
file(TO_CMAKE_PATH "${library}" library)
set(references [[{"protocol":"pipelang.source-library-references.v1","libraries":[{"descriptor":"library.json"}]}]])
string(JSON references SET "${references}" libraries 0 root "\"${library}\"")
string(JSON references SET "${references}" libraries 0 sha256 "\"${descriptor}\"")
file(WRITE "${WORK}/streams.json" "${references}")
set(stream_options "-DPipeLangFileStreams_DIR=${package}/lib/cmake/PipeLangFileStreams"
    "-DPIPELANG_FILE_STREAMS_MANIFEST_SHA256=${streams_pin}" "-DPIPELANG_TEST_REFERENCES=${WORK}/streams.json")
set(source "${repo}/tests/portable-file-streams")
run("${CMAKE_COMMAND}" -S "${source}" -B stream-consumer ${settings} ${stream_options})
run("${CMAKE_COMMAND}" --build stream-consumer --parallel 1)
run("${WORK}/stream-consumer/portable-file-streams${suffix}" "${WORK}/unicode" "${WORK}/redirected")

# Reject a stale consumer pin at configuration, before generating any model.
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${source}" -B stale-consumer ${settings} ${stream_options}
    -DPIPELANG_CORE_MANIFEST_SHA256=stale WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE status
    OUTPUT_QUIET ERROR_VARIABLE diagnostic)
if(status EQUAL 0 OR NOT diagnostic MATCHES "Dependency manifest differs")
    message(FATAL_ERROR "Installed streams did not reject a stale SDK: ${diagnostic}")
endif()
# Keep both installed packages and their identities. Generated models,
# object files and the two consumer builds are private to this check.
list(APPEND probes workspace-consumer/installed-consumer workspace-consumer/portable-workspace
    stream-consumer/portable-file-streams)
set(consumer_builds "${WORK}/workspace-build" "${WORK}/streams-build"
    "${WORK}/workspace-consumer" "${WORK}/stream-consumer" "${WORK}/stale-consumer")
message(STATUS "Relocated workspace and streams passed for SDK ${DIGEST}, FileStreams ${streams_pin}")
