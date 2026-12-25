# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
include("${CMAKE_CURRENT_LIST_DIR}/native-machine.cmake")
string(TOLOWER "$ENV{RUNNER_OS}-$ENV{RUNNER_ARCH}" host)
require_native_machine("$ENV{DOCKPIPE_BIN}" "${host}")
file(APPEND "$ENV{GITHUB_STEP_SUMMARY}" "Host `${host}`, DockPipe `${host}`\n")
