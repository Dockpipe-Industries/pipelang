# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
if(CMAKE_HOST_WIN32)
    # PowerShell supplies native drive paths. CMake re-parses generated
    # source lists and would interpret components such as \\a as escapes.
    file(TO_CMAKE_PATH "${WORK}" WORK)
    file(TO_CMAKE_PATH "${SDK}" SDK)
endif()
# The SDK test suite already owns the proof's consumer directory. Keep the
# entire SQLite build and its disposable databases in a fresh subtree.
set(proof "${WORK}")
set(WORK "${proof}/sqlite")
if(NOT IS_ABSOLUTE "${proof}" OR EXISTS "${WORK}" OR IS_SYMLINK "${WORK}")
    message(FATAL_ERROR "Require a fresh SQLite qualification directory")
endif()
file(SHA256 "${proof}/sqlite.zip" digest)
if(NOT digest STREQUAL "0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9")
    message(FATAL_ERROR "SQLite archive changed after admission")
endif()
file(MAKE_DIRECTORY "${WORK}")
file(ARCHIVE_EXTRACT INPUT "${proof}/sqlite.zip" DESTINATION "${WORK}/source"
    PATTERNS "sqlite-amalgamation-3540100/sqlite3.c" "sqlite-amalgamation-3540100/sqlite3.h")
get_filename_component(module "${CMAKE_CURRENT_LIST_DIR}/../../../../modules/sqlite" ABSOLUTE)
set(tools "-DCMAKE_CXX_COMPILER:FILEPATH=${CXX}" "-DCMAKE_PREFIX_PATH=${SDK}")
if(CMAKE_HOST_WIN32)
    list(APPEND tools -G Ninja "-DCMAKE_MAKE_PROGRAM:FILEPATH=${NINJA}"
        "-DCMAKE_C_COMPILER:FILEPATH=${CC}" "-DCMAKE_RC_COMPILER:FILEPATH=${RC}"
        "-DCMAKE_EXE_LINKER_FLAGS=-static")
    set(suffix .exe)
elseif(CMAKE_HOST_APPLE)
    list(APPEND tools "-DCMAKE_C_COMPILER:FILEPATH=/usr/bin/clang")
else()
    list(APPEND tools "-DCMAKE_C_COMPILER:FILEPATH=/usr/bin/cc")
endif()

function(run)
    execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${WORK}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

run("${SDK}/bin/pipelang-sdk-tool${suffix}" verify --prefix "${SDK}"
    --manifest "${SDK}/share/pipelang-model/sdk-manifest.json" --sha256 "${DIGEST}")
run("${CMAKE_COMMAND}" -S "${module}" -B build ${tools}
    -DCMAKE_INSTALL_LIBDIR=lib -DPIPELANG_SQLITE_OPTIMIZATION=O1
    "-DPIPELANG_SQLITE_MODEL_MANIFEST_SHA256=${DIGEST}"
    "-DPIPELANG_SQLITE_SOURCE_DIRECTORY:PATH=${WORK}/source/sqlite-amalgamation-3540100")
run("${CMAKE_COMMAND}" --build build --parallel 1)
run("${CMAKE_COMMAND}" --install build --prefix "${WORK}/install")
file(RENAME "${WORK}/install" "${WORK}/moved")
run("${CMAKE_COMMAND}" -S "${module}/tests/installed" -B consumer ${tools}
    "-DPipeLangSqlite_DIR=${WORK}/moved/lib/cmake/PipeLangSqlite")
run("${CMAKE_COMMAND}" --build consumer --parallel 1)
run("${WORK}/consumer/installed-sqlite${suffix}" "${WORK}/db")
file(SHA256 "${WORK}/moved/lib/libpipelang_sqlite.a" library)
file(SHA256 "${WORK}/consumer/installed-sqlite${suffix}" consumer)
file(WRITE "${proof}/sqlite.sha256"
    "${digest}  sqlite.zip\n"
    "${library}  moved/lib/libpipelang_sqlite.a\n"
    "${consumer}  consumer/installed-sqlite${suffix}\n")

# Only the package job's verified copy and the private test tree are spent.
# The caller's archive and the SDK under test remain outside both paths.
file(REMOVE "${proof}/sqlite.zip")
file(REMOVE_RECURSE "${WORK}")
message(STATUS "Installed SQLite passed: SDK=${DIGEST} source=${digest} library=${library}")
