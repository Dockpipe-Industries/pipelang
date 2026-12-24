cmake_minimum_required(VERSION 3.22)

# Linux splits the compiler and library suites. Desktop runners execute
# the same inventory in two combined shards.
file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/portable-fixtures.txt" inventory)
set(groups language extended projects compiler-models compiler-flow compiler-async libraries-core libraries-json)
set(required)
set(known)
foreach(entry IN LISTS inventory)
    if(NOT entry MATCHES "^([a-z-]+) ([a-z0-9_-]+)$")
        message(FATAL_ERROR "Malformed portable fixture entry '${entry}'")
    endif()
    set(group "${CMAKE_MATCH_1}")
    set(fixture "${CMAKE_MATCH_2}")
    if(NOT group IN_LIST groups OR fixture IN_LIST known)
        message(FATAL_ERROR "Invalid group or duplicate fixture '${entry}'")
    endif()
    list(APPEND known "${fixture}")
    if(SHARD STREQUAL "all" OR SHARD STREQUAL group OR
       (SHARD STREQUAL "compiler" AND group MATCHES "^compiler-") OR
       (SHARD STREQUAL "libraries-runtime" AND group MATCHES "^libraries-"))
        list(APPEND required "${fixture}")
    endif()
endforeach()
if(NOT required)
    message(FATAL_ERROR "Empty or unknown portable fixture shard '${SHARD}'")
endif()

file(STRINGS "${PROOF}/executed-fixtures.txt" executed)
foreach(fixture IN LISTS executed)
    if(NOT fixture IN_LIST required)
        message(FATAL_ERROR "${SHARD} ran unexpected or duplicate fixture '${fixture}'")
    endif()
    list(REMOVE_ITEM required "${fixture}")
endforeach()
if(required)
    message(FATAL_ERROR "${SHARD} missed required fixtures: ${required}")
endif()
list(LENGTH executed count)
message(STATUS "${SHARD} verified ${count} portable fixtures: ${executed}")

if(DEFINED ENV{GITHUB_STEP_SUMMARY} AND NOT "$ENV{GITHUB_STEP_SUMMARY}" STREQUAL "")
    file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/portable-fixtures.txt" inventory_digest)
    list(SORT executed)
    list(JOIN executed ", " cases)
    file(APPEND "$ENV{GITHUB_STEP_SUMMARY}"
        "### Native fixture results for ${SHARD}\n\n"
        "Revision `$ENV{GITHUB_SHA}` on $ENV{RUNNER_OS} $ENV{RUNNER_ARCH}\n\n"
        "Inventory SHA-256 `${inventory_digest}`\n\n"
        "${count} executed cases, zero missing\n\n${cases}\n\n")
endif()
