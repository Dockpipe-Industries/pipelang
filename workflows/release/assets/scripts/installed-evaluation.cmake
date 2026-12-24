# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compare native execution with the model compiler shipped in the same SDK.
set(evaluation "${repo}/workflows/native.debug/assets")
function(generate_reference fixture)
    set(directory "${WORK}/${fixture}")
    file(MAKE_DIRECTORY "${directory}")
    set(source "${evaluation}/${fixture}.pipe")
    file(READ "${source}" text)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")
    string(REPLACE "\n" "\\n" text "${text}")
    string(REPLACE "\t" "\\t" text "${text}")
    file(WRITE "${directory}/reference-input.json"
        "{\"protocol\":\"pipelang.native-model-project.v1\",\"entry\":\"NativeProof.${fixture}\","
        "\"namespace\":\"reference\",\"modules\":[{\"name\":\"NativeProof.${fixture}\","
        "\"path\":\"${fixture}.pipe\",\"source\":\"${text}\"}]}")
    execute_process(COMMAND "${SDK}/bin/pipelang-modelc${suffix}"
        INPUT_FILE "${directory}/reference-input.json" OUTPUT_VARIABLE response
        WORKING_DIRECTORY "${directory}" TIMEOUT 60 COMMAND_ERROR_IS_FATAL ANY)
    string(JSON accepted GET "${response}" ok)
    if(NOT accepted)
        message(FATAL_ERROR "Installed model compiler rejected the evaluation reference")
    endif()
    string(JSON header GET "${response}" header)
    string(JSON types GET "${response}" types_header)
    file(WRITE "${directory}/Model.hpp" "${header}")
    file(WRITE "${directory}/Types.hpp" "${types}")
endfunction()

generate_reference(EvaluationBudget)
set(source "${evaluation}/EvaluationBudget.pipe")

set(driver "${WORK}/evaluation-driver${extension}")
run("${CXX}" ${flags} -O2 "-I${WORK}/EvaluationBudget" -c "${evaluation}/EvaluationBudget.cpp" -o "${driver}")
foreach(profile debug release)
    set(name "evaluation-${profile}")
    set(object "${WORK}/${name}${extension}")
    run("${objectc}" --source "${source}" --entry NativeProof.EvaluationBudget.Session.Run
        --host-symbol proof_evaluation_budget --llc "${emitter}" --profile "${profile}" --output "${object}")
    run("${CXX}" ${flags} ${runtime_link} "${driver}" "${object}" "${archive}" ${libraries}
        -o "${WORK}/${name}${suffix}")
    require_native_machine("${WORK}/${name}${suffix}" "${installed_machine}")
    run("${WORK}/${name}${suffix}")
    list(APPEND probes "${name}")
endforeach()

# Compare identical work. Report raw samples without treating shared runner
# timing as a calibrated performance budget.
generate_reference(IntegerFold)
set(benchmark "${evaluation}/IntegerFoldBenchmark.cpp")
run("${CXX}" ${flags} -O2 -DCPP_REFERENCE "-I${WORK}/IntegerFold" "${benchmark}" ${libraries}
    -o "${WORK}/fold-reference${suffix}")
foreach(profile debug release)
    set(object "${WORK}/fold-${profile}${extension}")
    run("${objectc}" --source "${evaluation}/IntegerFold.pipe"
        --entry NativeProof.IntegerFold.Session.Run --host-symbol proof_integer_fold
        --llc "${emitter}" --profile "${profile}" --output "${object}")
    run("${CXX}" ${flags} ${runtime_link} -O2 "${benchmark}" "${object}" "${archive}" ${libraries}
        -o "${WORK}/fold-${profile}${suffix}")
endforeach()
foreach(profile reference debug release)
    set(program "${WORK}/fold-${profile}${suffix}")
    require_native_machine("${program}" "${installed_machine}")
    execute_process(COMMAND "${program}" --measure WORKING_DIRECTORY "${WORK}" TIMEOUT 30
        OUTPUT_VARIABLE elapsed OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(NOT elapsed MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Invalid ${profile} integer fold timing")
    endif()
    file(APPEND "${WORK}/evaluation-times.tsv" "${installed_machine}\tfold-${profile}\t${elapsed}\n")
    message(STATUS "${installed_machine} fold-${profile} 80 x 4096 iterations in ${elapsed} us")
    list(APPEND probes "fold-${profile}")
endforeach()
