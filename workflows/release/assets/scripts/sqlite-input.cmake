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
    # Only accept the pinned bytes from the two official HTTPS endpoints.
    foreach(host IN ITEMS sqlite.org www.sqlite.org sqlite.org)
        set(url "https://${host}/2026/sqlite-amalgamation-3540100.zip")
        if(CMAKE_HOST_APPLE)
            # Use the macOS system TLS client and report the HTTP status.
            execute_process(COMMAND /usr/bin/curl --disable --fail --silent --show-error
                --proto =https --proto-redir =https --location --max-time 60
                --write-out "%{response_code}" --output "${OUTPUT}.download" "${url}"
                OUTPUT_VARIABLE response RESULT_VARIABLE code)
        else()
            file(DOWNLOAD "${url}" "${OUTPUT}.download" STATUS response TLS_VERIFY ON TIMEOUT 60
                HTTPHEADER "User-Agent: PipeLang-SDK-qualification/1")
            list(GET response 0 code)
        endif()
        if(code EQUAL 0)
            file(SHA256 "${OUTPUT}.download" actual)
            if(NOT actual STREQUAL pin)
                message(FATAL_ERROR "SQLite archive checksum mismatch")
            endif()
            file(RENAME "${OUTPUT}.download" "${OUTPUT}")
            return()
        endif()
        message(STATUS "SQLite archive unavailable on ${host} (${response})")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 2)
    endforeach()
    message(FATAL_ERROR "Cannot acquire the pinned SQLite archive")
else()
    message(STATUS "Optional installed SQLite check requires PIPELANG_SQLITE_AMALGAMATION_ARCHIVE")
endif()
