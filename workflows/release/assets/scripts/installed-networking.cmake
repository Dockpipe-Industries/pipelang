# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# These are the same authored programs used in the standalone Linux campaign.
# Descriptor fault injection remains in its native linker-specific workflow.
function(build_network_case name source entry profile)
    set(root "${WORK}/${name}-project")
    file(COPY "${tcp}/${source}.pipe" DESTINATION "${root}/src")
    set(object "${WORK}/${name}${extension}")
    run("${objectc}" --runtime --profile "${profile}" --target host --llc "${emitter}"
        --entry "${entry}" --project-root "${root}" --project-entry "${source}.pipe"
        --source-libraries "${WORK}/libraries.json" --sdk-prefix "${SDK}"
        --sdk-manifest "${manifest}" --sdk-manifest-sha256 "${DIGEST}" --output "${object}")
    run("${CXX}" ${flags} ${runtime_link} "${object}" "${archive}" ${libraries} -o "${WORK}/${name}${suffix}")
    execute_process(COMMAND "${WORK}/${name}${suffix}" ${ARGN} WORKING_DIRECTORY "${WORK}"
        TIMEOUT 10 COMMAND_ERROR_IS_FATAL ANY OUTPUT_VARIABLE result OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "${name} returned ${result}")
    endif()
endfunction()

# Darwin requires an explicit interface alias to bind 127.0.0.2. Use the
# configured primary loopback there while retaining alias coverage elsewhere.
set(peer_entry NativeProof.Tcp.Entry.Run)
if(CMAKE_HOST_APPLE)
    set(peer_entry NativeProof.Tcp.Entry.RunPrimary)
endif()

foreach(profile IN ITEMS debug release)
    build_network_case("peers-${profile}" Entry "${peer_entry}" "${profile}")
    build_network_case("byte-lifetime-${profile}" SynchronousByteLifetime
        NativeProof.SynchronousByteLifetime.Entry.Run "${profile}" lifetime-input)
    build_network_case("root-release-${profile}" SynchronousByteRootRelease
        NativeProof.SynchronousByteRootRelease.Entry.Run "${profile}" root-input)
    list(APPEND probes "peers-${profile}" "byte-lifetime-${profile}" "root-release-${profile}")
endforeach()

set(stack "${WORK}/stack")
file(COPY "${tcp}/StackBudget.pipe" DESTINATION "${stack}/src")
set(stack_args --runtime --profile release --target host --llc "${emitter}"
    --project-root "${stack}" --project-entry StackBudget.pipe
    --source-libraries "${WORK}/libraries.json" --sdk-prefix "${SDK}"
    --sdk-manifest "${manifest}" --sdk-manifest-sha256 "${DIGEST}")
run("${objectc}" ${stack_args} --entry NativeProof.TcpStackBudget.App.Admit --output "${stack}/admitted${extension}")
execute_process(COMMAND "${objectc}" ${stack_args} --entry NativeProof.TcpStackBudget.App.Reject
    --output "${stack}/rejected${extension}" WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE result ERROR_VARIABLE reason TIMEOUT 30)
if(NOT result STREQUAL "1" OR EXISTS "${stack}/rejected${extension}" OR
   NOT reason MATCHES "native recursive call chain exceeds the stack storage limit")
    message(FATAL_ERROR "Unexpected networking stack budget decision -- ${reason}")
endif()
