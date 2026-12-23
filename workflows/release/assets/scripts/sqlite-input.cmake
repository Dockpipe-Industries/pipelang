# Only package qualification needs this input. The SDK build and install
# remain independent of SQLite and of the network.
cmake_minimum_required(VERSION 3.21)
set(pin 0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9)
if(DEFINED ENV{PIPELANG_SQLITE_AMALGAMATION_ARCHIVE} AND NOT "$ENV{PIPELANG_SQLITE_AMALGAMATION_ARCHIVE}" STREQUAL "")
    set(source "$ENV{PIPELANG_SQLITE_AMALGAMATION_ARCHIVE}")
    file(SHA256 "${source}" actual)
    if(NOT actual STREQUAL pin)
        message(FATAL_ERROR "SQLite archive checksum mismatch")
    endif()
    file(COPY_FILE "${source}" "${OUTPUT}")
elseif("$ENV{GITHUB_ACTIONS}" STREQUAL "true")
    file(DOWNLOAD "https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip"
        "${OUTPUT}" EXPECTED_HASH "SHA256=${pin}" TLS_VERIFY ON TIMEOUT 90)
else()
    message(STATUS "Optional installed SQLite check requires PIPELANG_SQLITE_AMALGAMATION_ARCHIVE")
endif()
