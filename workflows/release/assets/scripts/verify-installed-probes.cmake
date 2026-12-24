# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21)
set(required files file-probe networking tcp-probe interop/debug interop/release encoding docs-renderer
    hosted-observation-debug hosted-observation-release
    peers-debug peers-release byte-lifetime-debug byte-lifetime-release root-release-debug root-release-release
    interop/borrowed-debug interop/borrowed-release interop/operation-debug interop/operation-release
    interop/provider-debug/consumer interop/provider-release/consumer
    workspace-consumer/installed-consumer workspace-consumer/portable-workspace
    stream-consumer/portable-file-streams)
list(APPEND required workspace-ownership resolver-recovery)
if(CMAKE_HOST_WIN32 OR CMAKE_HOST_APPLE)
    list(APPEND required shared/files shared/networking)
endif()
if(CMAKE_HOST_WIN32)
    list(APPEND required workspace-paths)
    set(suffix .exe)
else()
    set(suffix "")
endif()
list(TRANSFORM required APPEND "${suffix}")

file(SHA256 "${PROOF}/relocated-sdk/share/pipelang-model/sdk-manifest.json" digest)
file(STRINGS "${PROOF}/libraries/qualified.sha256" entries)
list(POP_FRONT entries manifest)
if(NOT manifest STREQUAL "${digest}  sdk-manifest.json")
    message(FATAL_ERROR "Installed probe receipt refers to a different SDK")
endif()
foreach(entry IN LISTS entries)
    if(NOT entry MATCHES "^([0-9a-f]+)  ([a-z0-9./-]+)$")
        message(FATAL_ERROR "Malformed installed probe receipt")
    endif()
    string(LENGTH "${CMAKE_MATCH_1}" length)
    set(probe "${CMAKE_MATCH_2}")
    if(NOT length EQUAL 64 OR NOT probe IN_LIST required)
        message(FATAL_ERROR "Invalid, repeated or unknown installed probe '${probe}'")
    endif()
    list(REMOVE_ITEM required "${probe}")
endforeach()
if(required)
    message(FATAL_ERROR "Missing installed consumers for SDK ${digest} -- ${required}")
endif()
