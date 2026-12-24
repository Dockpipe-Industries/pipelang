# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
include("${repo}/workflows/check/assets/scripts/native-machine.cmake")

function(check_native_result executable expected_status expected_output expected_error)
    execute_process(COMMAND "${executable}" ${ARGN} WORKING_DIRECTORY "${work}/away"
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error TIMEOUT 10)
    if(NOT status STREQUAL expected_status OR NOT output STREQUAL expected_output OR NOT error STREQUAL expected_error)
        message(FATAL_ERROR "Native profile mismatch for ${executable}: ${status} ${output} ${error}")
    endif()
endfunction()

function(check_native_profiles)
    set(root "${work}/native profiles")
    file(MAKE_DIRECTORY "${root}/src" "${work}/away")
    file(COPY "${repo}/workflows/native.debug/assets/IndependentCancellation.pipe" DESTINATION "${root}/src")
    foreach(profile debug release)
        set(tools ${application_tools})
        list(TRANSFORM tools REPLACE "^release$" "${profile}")
        set(single "${root}/checked-${profile}${suffix}")
        set(build "${cli}" build --source "${repo}/examples/native/Standalone.pipe"
            --entry Standalone.App.Checked --output "${single}" ${tools})
        run_checked(${build})
        require_native_machine("${single}" "${application_target}")
        check_native_result("${single}" 0 "42\n" "" 41)
        check_native_result("${single}" 1 "" "negative input\n" -1)

        # A rejected link SDK must leave the last good executable usable.
        file(SHA256 "${single}" original)
        list(FIND build --link-sdk-sha256 position)
        math(EXPR position "${position} + 1")
        list(REMOVE_AT build ${position})
        string(REPEAT "0" 64 invalid)
        list(INSERT build ${position} "${invalid}")
        execute_process(COMMAND ${build} WORKING_DIRECTORY "${work}" RESULT_VARIABLE rejected
            ERROR_VARIABLE reason TIMEOUT 120)
        file(SHA256 "${single}" after)
        if(rejected STREQUAL "0" OR NOT reason MATCHES "SDK manifest checksum mismatch" OR NOT after STREQUAL original)
            message(FATAL_ERROR "Invalid link inputs did not preserve the executable: ${reason}")
        endif()
        check_native_result("${single}" 0 "42\n" "" 41)

        set(loop "${root}/loop-${profile}${suffix}")
        run_checked("${cli}" build --source "${repo}/workflows/native.debug/assets/LoopOutcomes.pipe"
            --entry NativeProof.LoopOutcomes.App.Run --output "${loop}" ${tools})
        require_native_machine("${loop}" "${application_target}")
        check_native_result("${loop}" 0 "42\n" "" 7 --require-suspension)
        check_native_result("${loop}" 0 "0\n" "" -9223372036854775808 --require-suspension)
        check_native_result("${loop}" 1 "" "integer addition overflow\n" 4 --require-suspension)
        check_native_result("${loop}" 1 "" "integer division by zero\n" 5 --require-suspension)
        check_native_result("${loop}" 1 "" "source evaluation budget exceeded\n" 6 --require-suspension)

        set(application "${root}/cancellation-${profile}${suffix}")
        run_checked("${cli}" build --project-root "${root}" --project-entry IndependentCancellation.pipe
            --entry NativeProof.IndependentCancellation.App.Run --output "${application}" ${tools})
        require_native_machine("${application}" "${application_target}")
        check_native_result("${application}" 0 "42\n" "" 0 --require-two-suspensions)
        check_native_result("${application}" 2 "" "operation cancelled\n" 1 --cancel-body-after-suspension)
        check_native_result("${application}" 2 "" "explicit cleanup cancelled\n" 2 --cancel-cleanup-after-second-suspension)
        check_native_result("${application}" 0 "42\n" "" 3 --cancel-cleanup-after-second-suspension)
    endforeach()
endfunction()

check_native_profiles()

function(check_example source entry)
    set(program "${work}/native profiles/${source}${suffix}")
    run_checked("${cli}" build --source "${repo}/examples/native/${source}.pipe"
        --entry "${source}.${entry}" --output "${program}" ${application_tools})
    require_native_machine("${program}" "${application_target}")
    check_native_result("${program}" 0 "42\n" "" ${ARGN})
endfunction()

check_example(Standalone App.Run)
check_example(Select Selection.Select 39)
check_example(CollectionsAsync App.Run 1)
check_example(SuspendingCollections App.Run 1 --require-suspension)
