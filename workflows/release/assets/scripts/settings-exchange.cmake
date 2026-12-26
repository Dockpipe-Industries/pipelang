# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Use reviewed PipeKit bytes as a warm cache. Only the installed SDK binds
# the host and materializes the project. No renderer libraries are required.
function(check_settings_consumer)
    get_filename_component(repo "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../../.." ABSOLUTE)
    set(example "${repo}/examples/pipeview-settings")
    set(project "${WORK}/settings")
    set(cache "${project}/cache")
    set(blobs "${cache}/local/blobs")
    file(MAKE_DIRECTORY "${blobs}" "${project}/src")
    file(COPY "${example}/pipelang.json" "${example}/pipelang.lock.json" DESTINATION "${project}")
    file(COPY "${example}/Settings.pipe" DESTINATION "${project}/src")
    file(READ "${project}/pipelang.lock.json" lock)
    set(revision 6116b57f65ddcc24ebc226600ea5f74f5df392a2)
    set(origin "https://raw.githubusercontent.com/Dockpipe-Industries/pipekit/${revision}")
    set(index 0)
    foreach(member Filament.pipe Forms/Controls.pview Forms/Controls.pxml)
        string(JSON name GET "${lock}" packages 0 sources ${index} path)
        string(JSON digest GET "${lock}" packages 0 sources ${index} sha256)
        string(LENGTH "${digest}" length)
        if(NOT name STREQUAL member OR NOT length EQUAL 64 OR NOT digest MATCHES "^[0-9a-f]+$")
            message(FATAL_ERROR "Unexpected locked settings member ${name}")
        endif()
        file(DOWNLOAD "${origin}/packages/PipeKit.Controls/src/${member}" "${blobs}/${digest}"
            TLS_VERIFY ON EXPECTED_HASH "SHA256=${digest}" TIMEOUT 60)
        math(EXPR index "${index} + 1")
    endforeach()

    execute_process(COMMAND "${cli}" package bind-host --project-root "${project}"
        WORKING_DIRECTORY "${project}" TIMEOUT 30 COMMAND_ERROR_IS_FATAL ANY)
    set(offline --project-root "${project}" --offline --cache "${cache}")
    execute_process(COMMAND "${cli}" package install ${offline}
        WORKING_DIRECTORY "${project}" TIMEOUT 30 COMMAND_ERROR_IS_FATAL ANY)
    file(READ "${project}/.pipelang/install.receipt" receipt)
    if(NOT receipt MATCHES "^downloads=0\n")
        message(FATAL_ERROR "Settings package did not restore offline on ${host}")
    endif()

    file(READ "${project}/.pipelang/references.json" references)
    string(JSON descriptor GET "${lock}" packages 0 descriptor_sha256)
    string(JSON restored GET "${references}" libraries 0 sha256)
    if(NOT restored STREQUAL descriptor)
        message(FATAL_ERROR "Settings restored a different controls package")
    endif()
    foreach(format pview pxml)
        set(asset "${cache}/local/sources-v1/${descriptor}/src/Forms/Controls.${format}")
        file(COPY_FILE "${asset}" "${project}/original.${format}")
        file(APPEND "${asset}" "\n")
        execute_process(COMMAND "${cli}" package install ${offline}
            WORKING_DIRECTORY "${project}" TIMEOUT 30 RESULT_VARIABLE result
            OUTPUT_VARIABLE output ERROR_VARIABLE output)
        if(NOT result MATCHES "^[1-9][0-9]*$" OR NOT output MATCHES "package[.]corrupt_source")
            message(FATAL_ERROR "Expected refusal of changed ${format} asset on ${host}: ${output}")
        endif()
        file(COPY_FILE "${project}/original.${format}" "${asset}")
    endforeach()

    foreach(backend native qt html)
        foreach(format pview pxml)
            execute_process(COMMAND "${cli}" bindings ${offline} --entry Settings.pipe
                --view-backend "${backend}" --namespace settings_app
                --sdk-prefix "${sdk}" --sdk-manifest "${manifest}" --sdk-manifest-sha256 "${host_digest}"
                --model-compiler "${sdk}/bin/pipelang-modelc${suffix}"
                --view-compiler "${sdk}/bin/pipelang-model-viewc${suffix}"
                --view "${example}/Settings.${format}" --output-directory "${project}/${backend}-${format}"
                WORKING_DIRECTORY "${project}" TIMEOUT 60 COMMAND_ERROR_IS_FATAL ANY)
        endforeach()
        set(outputs model.json view.json Model.hpp ModelView.hpp)
        if(backend STREQUAL "html")
            list(APPEND outputs ModelView.pipe)
        endif()
        foreach(output IN LISTS outputs)
            file(SHA256 "${project}/${backend}-pview/${output}" expected)
            file(SHA256 "${project}/${backend}-pxml/${output}" actual)
            if(NOT actual STREQUAL expected)
                message(FATAL_ERROR "${host} settings bindings differ for ${backend} ${output}")
            endif()
        endforeach()
        message(STATUS "${host}: equivalent installed ${backend} settings bindings for pview and pxml")
    endforeach()
    foreach(input pipelang.json pipelang.lock.json)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${example}/${input}" "${project}/${input}"
            COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
endfunction()
check_settings_consumer()
