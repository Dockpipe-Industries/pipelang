# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Both objects have already passed the static application tests.
function(check_desktop_runtime)
    include("${runtime}/StageDesktopRuntime.cmake")
    set(bundle "${WORK}/shared-stage")
    file(MAKE_DIRECTORY "${bundle}")
    pipelang_stage_desktop_runtime("${bundle}" "${DIGEST}")
    foreach(program files networking)
        run("${CXX}" ${flags} "${WORK}/${program}${extension}" ${PIPELANG_DESKTOP_RUNTIME_LINK}
            ${libraries} -o "${bundle}/${program}${suffix}")
    endforeach()

    set(moved "${WORK}/shared")
    file(RENAME "${bundle}" "${moved}")
    set(library "${moved}/${PIPELANG_DESKTOP_RUNTIME_NAME}")
    # Use the real deployed binary to test the opposite architecture admission.
    if(CMAKE_HOST_WIN32)
        set(platform windows)
    else()
        set(platform macos)
    endif()
    if(triple MATCHES "^x86_64-")
        set(opposite "${platform}-arm64")
    else()
        set(opposite "${platform}-x64")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DRUNTIME=${runtime}" "-DBINARY=${library}"
        "-DOPPOSITE=${opposite}" -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
        TIMEOUT 10 RESULT_VARIABLE status ERROR_VARIABLE error)
    if(status STREQUAL "0" OR NOT error MATCHES "does not match[ \r\n]+${opposite}")
        message(FATAL_ERROR "Wrong-target admission did not reject ${library}: ${error}")
    endif()

    run("${moved}/files${suffix}" "shared output" blocked)
    file(READ "${WORK}/shared output" content)
    if(NOT content STREQUAL "pipe")
        message(FATAL_ERROR "Relocated shared application returned unexpected contents")
    endif()
    run("${moved}/networking${suffix}" 0)

    file(RENAME "${library}" "${library}.saved")
    execute_process(COMMAND "${moved}/networking${suffix}" 0 WORKING_DIRECTORY "${WORK}"
        TIMEOUT 10 RESULT_VARIABLE missing OUTPUT_QUIET ERROR_QUIET)
    if(missing STREQUAL "0" OR missing MATCHES "timeout")
        message(FATAL_ERROR "Shared application did not fail promptly without its runtime")
    endif()
    run("${WORK}/networking${suffix}" 0)

    # Reject a different payload before loading it or replacing the file.
    file(COPY_FILE "${WORK}/networking${suffix}" "${library}")
    file(SHA256 "${library}" before)
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DRUNTIME=${runtime}" "-DBUNDLE=${moved}"
        "-DEXPECTED=${DIGEST}" -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
        TIMEOUT 100 RESULT_VARIABLE rejected ERROR_VARIABLE reason)
    file(SHA256 "${library}" after)
    if(rejected STREQUAL "0" OR NOT reason MATCHES "differs from the pinned SDK" OR NOT before STREQUAL after)
        message(FATAL_ERROR "Mismatched shared runtime was not preserved and rejected: ${reason}")
    endif()
    file(REMOVE "${library}")
    file(RENAME "${library}.saved" "${library}")
    pipelang_stage_desktop_runtime("${moved}" "${DIGEST}")
    set(probes ${probes} shared/files shared/networking PARENT_SCOPE)
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    if(DEFINED OPPOSITE)
        include("${RUNTIME}/NativeMachine.cmake")
        require_native_machine("${BINARY}" "${OPPOSITE}")
        return()
    endif()
    include("${RUNTIME}/StageDesktopRuntime.cmake")
    pipelang_stage_desktop_runtime("${BUNDLE}" "${EXPECTED}")
else()
    check_desktop_runtime()
endif()
