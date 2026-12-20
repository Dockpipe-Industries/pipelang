cmake_minimum_required(VERSION 3.21.1)
# Install only the exact DockPipe identity committed in dockpipe.lock.json.
if(NOT DEFINED OUTPUT_DIRECTORY OR NOT IS_ABSOLUTE "${OUTPUT_DIRECTORY}")
    message(FATAL_ERROR "Set -DOUTPUT_DIRECTORY to a fresh absolute directory")
endif()
get_filename_component(source_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(EXISTS "${source_root}/dockpipe.config.json")
    file(READ "${source_root}/dockpipe.config.json" config)
    string(JSON version GET "${config}" dockpipe_version)
elseif(DEFINED DOCKPIPE_VERSION AND NOT DOCKPIPE_VERSION STREQUAL "")
    # Remote delivery owns its minimal project config; it never copies the sender's.
    # The explicit producer version must still match every committed artifact pin.
    set(version "${DOCKPIPE_VERSION}")
else()
    message(FATAL_ERROR "Set the exact DOCKPIPE_VERSION for source-only remote delivery")
endif()
file(READ "${source_root}/dockpipe.lock.json" lock)
string(JSON locked_version GET "${lock}" dockpipe version)
if(NOT version STREQUAL locked_version)
    message(FATAL_ERROR "DockPipe config and lock versions differ")
endif()
cmake_host_system_information(RESULT architecture QUERY OS_PLATFORM)
if(architecture MATCHES "^(x86_64|AMD64|amd64)$")
    set(architecture amd64)
elseif(architecture MATCHES "^(aarch64|arm64|ARM64)$")
    set(architecture arm64)
else()
    message(FATAL_ERROR "No locked DockPipe architecture: ${architecture}")
endif()
string(TOLOWER "${CMAKE_HOST_SYSTEM_NAME}" system)
# Only the orchestration CLI uses Windows x64 emulation. The SDK build
# selects its native toolchain independently from the OS architecture.
if(system STREQUAL "windows" AND architecture STREQUAL "arm64")
    set(architecture amd64)
endif()
set(target "${system}/${architecture}")
# The restricted M6 workflow is pinned independently of this checkout.
# Reuse the same checked producer as the hosted PR jobs on that runner.
if(APPLE AND architecture STREQUAL "arm64" AND NOT DEFINED ARCHIVE AND
   "$ENV{GITHUB_EVENT_NAME}" STREQUAL "pull_request" AND
   OUTPUT_DIRECTORY STREQUAL "$ENV{RUNNER_TEMP}/dockpipe")
    set(tools "$ENV{RUNNER_TEMP}/dockpipe-pr-tools")
    if(EXISTS "${tools}")
        message(FATAL_ERROR "Use fresh bootstrap scratch")
    endif()
    file(MAKE_DIRECTORY "${tools}")
    set(recipe f4dd4073440988b53fa8971c44c3adc461f00adb)
    execute_process(COMMAND git init --quiet "${tools}/producer"
        TIMEOUT 30 COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git -C "${tools}/producer" fetch --no-tags --depth 1
        https://github.com/Dockpipe-Industries/dockpipe.git "${recipe}"
        TIMEOUT 180 COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git -C "${tools}/producer" show
        "${recipe}:.github/actions/locked-cli/build.cmake"
        OUTPUT_FILE "${tools}/build.cmake" TIMEOUT 30 COMMAND_ERROR_IS_FATAL ANY)
    file(SHA256 "${tools}/build.cmake" recipe_hash)
    if(NOT recipe_hash STREQUAL "75a34691552faa81feaa80d0312ae2b86b0871f3ef39fee92c3f99562a12b711")
        message(FATAL_ERROR "Unexpected DockPipe bootstrap recipe")
    endif()
    set(go_root "${tools}/go")
    file(DOWNLOAD
        "https://github.com/actions/go-versions/releases/download/1.26.12-48338781608/go-1.26.12-darwin-arm64.tar.gz"
        "${tools}/go.tar.gz" TLS_VERIFY ON TIMEOUT 180
        EXPECTED_HASH SHA256=9cd01a8385883b7d70a292e349a9c3a9147bc8ce64a4f1228d2adb2c03c5d40e)
    file(ARCHIVE_EXTRACT INPUT "${tools}/go.tar.gz" DESTINATION "${go_root}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env
        "PATH=${go_root}/bin:$ENV{PATH}" "GOROOT=${go_root}"
        "GOPATH=${tools}/modules" "GOCACHE=${tools}/cache"
        "${CMAKE_COMMAND}" -P "${tools}/build.cmake"
        WORKING_DIRECTORY "${source_root}" RESULT_VARIABLE result TIMEOUT 1200)
    file(REMOVE_RECURSE "${tools}")
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "M6 candidate reproduction failed: ${result}")
    endif()
    return()
endif()
foreach(key url sha256 size_bytes executable executable_size_bytes)
    string(JSON ${key} GET "${lock}" dockpipe artifacts "${target}" "${key}")
endforeach()
string(JSON release GET "${lock}" dockpipe release)
set(official "https://github.com/Dockpipe-Industries/dockpipe/releases/download/${release}/")
string(FIND "${url}" "${official}" prefix_position)
if(NOT prefix_position EQUAL 0 OR NOT executable MATCHES "^dockpipe(\\.exe)?$")
    message(FATAL_ERROR "Untrusted DockPipe lock entry")
endif()
if(EXISTS "${OUTPUT_DIRECTORY}")
    message(FATAL_ERROR "Use a fresh output directory")
endif()
file(MAKE_DIRECTORY "${OUTPUT_DIRECTORY}/staging")
set(candidate "${OUTPUT_DIRECTORY}/staging/${executable}")
if(BUILD_CANDIDATE)
    if(DEFINED ARCHIVE OR NOT system STREQUAL "linux")
        message(FATAL_ERROR "Source qualification requires Linux and no archive override")
    endif()
    string(JSON source_sha GET "${lock}" dockpipe source_sha)
    string(LENGTH "${source_sha}" source_length)
    if(NOT source_length EQUAL 40 OR NOT source_sha MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "DockPipe source must be a full commit")
    endif()
    set(recipe "84bff88833ba72cd797980e9cd9c5ff4c1689a8b")
    execute_process(
        COMMAND docker buildx build
            --build-arg "SOURCE_SHA=${source_sha}"
            --build-arg "CLI_VERSION=${version}"
            --output "type=local,dest=${OUTPUT_DIRECTORY}/staging"
            "https://github.com/Dockpipe-Industries/dockpipe.git#${recipe}:workflows/build/cli-candidate/assets/bootstrap"
        TIMEOUT 600
        COMMAND_ERROR_IS_FATAL ANY)
else()
    set(payload "${OUTPUT_DIRECTORY}/release.archive")
    if(DEFINED ARCHIVE)
        file(COPY_FILE "${ARCHIVE}" "${payload}")
    else()
        file(DOWNLOAD "${url}" "${payload}" EXPECTED_HASH "SHA256=${sha256}"
            TLS_VERIFY ON TIMEOUT 90 STATUS download_status)
        list(GET download_status 0 download_result)
        if(NOT download_result EQUAL 0)
            message(FATAL_ERROR "Locked download failed: ${download_status}")
        endif()
    endif()
    file(SIZE "${payload}" actual_size)
    file(SHA256 "${payload}" actual_hash)
    if(NOT actual_size EQUAL size_bytes OR NOT actual_hash STREQUAL sha256)
        message(FATAL_ERROR "DockPipe archive identity differs from the lock")
    endif()
    # Checksummed official archives only; extract the one required executable.
    file(ARCHIVE_EXTRACT INPUT "${payload}" DESTINATION "${OUTPUT_DIRECTORY}/staging" PATTERNS "${executable}")
    file(REMOVE "${payload}")
endif()
if(IS_SYMLINK "${candidate}" OR IS_DIRECTORY "${candidate}" OR NOT EXISTS "${candidate}")
    message(FATAL_ERROR "Locked executable is not a regular file")
endif()
file(SIZE "${candidate}" candidate_size)
if(NOT candidate_size EQUAL executable_size_bytes)
    message(FATAL_ERROR "DockPipe executable size differs from the lock")
endif()
string(JSON executable_sha256 GET "${lock}" dockpipe artifacts "${target}" executable_sha256)
file(SHA256 "${candidate}" actual_executable_hash)
if(NOT actual_executable_hash STREQUAL executable_sha256)
    message(FATAL_ERROR "DockPipe executable digest differs from the lock")
endif()
file(CHMOD "${candidate}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
execute_process(COMMAND "${candidate}" --version OUTPUT_VARIABLE actual_version
    ERROR_VARIABLE diagnostic RESULT_VARIABLE result TIMEOUT 15)
if(NOT result EQUAL 0 OR NOT diagnostic STREQUAL "" OR NOT actual_version STREQUAL "${version}\n")
    message(FATAL_ERROR "DockPipe version differs")
endif()
file(RENAME "${candidate}" "${OUTPUT_DIRECTORY}/${executable}")
file(REMOVE_RECURSE "${OUTPUT_DIRECTORY}/staging")
if(DEFINED ENV{GITHUB_ENV})
    file(APPEND "$ENV{GITHUB_ENV}" "DOCKPIPE_BIN=${OUTPUT_DIRECTORY}/${executable}\n")
endif()
message(STATUS "Verified DockPipe ${version}: ${OUTPUT_DIRECTORY}/${executable}")
