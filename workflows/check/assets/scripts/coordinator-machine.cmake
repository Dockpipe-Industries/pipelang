# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
include("${CMAKE_CURRENT_LIST_DIR}/native-machine.cmake")
string(TOLOWER "$ENV{RUNNER_OS}-$ENV{RUNNER_ARCH}" host)
set(coordinator "${host}")
file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/../../../../dockpipe.lock.json" lock_digest)
if(host STREQUAL "windows-arm64" AND
   lock_digest STREQUAL "c16c250b3031ff2629ad7eaa95ec1929e217a6d5ea25e85bf9e2aeea5f399c25")
    # The current lock only contains the Windows x64 coordinator (#374).
    set(coordinator windows-x64)
endif()
require_native_machine("$ENV{DOCKPIPE_BIN}" "${coordinator}")
file(APPEND "$ENV{GITHUB_STEP_SUMMARY}" "Host `${host}`, DockPipe `${coordinator}`")
if(NOT host STREQUAL coordinator)
    file(APPEND "$ENV{GITHUB_STEP_SUMMARY}" " (emulated coordinator, #374)")
endif()
file(APPEND "$ENV{GITHUB_STEP_SUMMARY}" "\n")
