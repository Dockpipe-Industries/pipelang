cmake_minimum_required(VERSION 3.21)

set(proof "$ENV{PIPELANG_NATIVE_TOOLCHAIN_PROOF}")
set(output "$ENV{PIPELANG_COMPILER_BENCHMARK_OUTPUT}")
set(revision "$ENV{PIPELANG_COMPILER_BENCHMARK_REVISION}")
set(runner_class "$ENV{PIPELANG_COMPILER_BENCHMARK_RUNNER_CLASS}")
if(NOT IS_ABSOLUTE "${proof}" OR NOT IS_DIRECTORY "${proof}/sdk")
    message(FATAL_ERROR "Select an absolute completed native toolchain proof")
endif()
if(CMAKE_HOST_WIN32)
    string(REPLACE "\\" "/" output "${output}")
endif()
if(NOT IS_ABSOLUTE "${output}" OR EXISTS "${output}" OR IS_SYMLINK "${output}")
    message(FATAL_ERROR "Select a fresh absolute compiler benchmark output directory")
endif()

# Resolve existing parents before interpreting any following path components.
# REAL_PATH on a missing leaf can leave symlinked parents unresolved.
cmake_path(GET output ROOT_PATH canonical_output)
cmake_path(GET output RELATIVE_PART relative_output)
string(REPLACE ";" "\\;" relative_output "${relative_output}")
string(REPLACE "/" ";" components "${relative_output}")
foreach(component IN LISTS components)
    if(component STREQUAL "" OR component STREQUAL ".")
        continue()
    endif()
    if(component STREQUAL "..")
        cmake_path(GET canonical_output PARENT_PATH canonical_output)
        continue()
    endif()
    cmake_path(APPEND canonical_output "${component}")
    if(EXISTS "${canonical_output}" OR IS_SYMLINK "${canonical_output}")
        if(NOT IS_DIRECTORY "${canonical_output}")
            message(FATAL_ERROR "Select a fresh absolute compiler benchmark output directory")
        endif()
        file(REAL_PATH "${canonical_output}" canonical_output)
    endif()
endforeach()
if(EXISTS "${canonical_output}" OR IS_SYMLINK "${canonical_output}")
    message(FATAL_ERROR "Select a fresh absolute compiler benchmark output directory")
endif()

file(REAL_PATH "${CMAKE_CURRENT_LIST_DIR}" script_directory)
file(REAL_PATH "${script_directory}/../../../.." source_root)
set(output "${canonical_output}")
if(CMAKE_HOST_WIN32)
    string(TOLOWER "${source_root}" source_root)
    string(TOLOWER "${canonical_output}" canonical_output)
endif()
cmake_path(IS_PREFIX source_root "${canonical_output}" NORMALIZE inside_source)
if(inside_source)
    message(FATAL_ERROR "The compiler benchmark output must be outside the repository")
endif()
if(revision STREQUAL "" OR runner_class STREQUAL "")
    message(FATAL_ERROR "Select the source revision and runner class for this compiler benchmark")
endif()

set(samples "$ENV{PIPELANG_COMPILER_BENCHMARK_SAMPLES}")
if(samples STREQUAL "")
    set(samples 3)
endif()
set(executable_suffix "")
if(CMAKE_HOST_WIN32)
    set(executable_suffix ".exe")
endif()
set(runner "${proof}/sdk/bin/pipelang-contained${executable_suffix}")
set(benchmark "${proof}/build/compiler-benchmark/pipelang-compiler-benchmark${executable_suffix}")
if(NOT EXISTS "${runner}" OR NOT EXISTS "${benchmark}")
    message(FATAL_ERROR "The selected native toolchain proof lacks the runner or benchmark executable")
endif()

set(arguments --sdk "${proof}/sdk" --runner "${runner}" --output "${output}/benchmark"
    --revision "${revision}" --runner-class "${runner_class}" --samples "${samples}")
foreach(option llc linker link-sdk link-sdk-sha256 macos-sysroot macos-sdk-version macos-deployment-target dsymutil
        sdk-archive warmups timeout go go-sha256 rustc rustc-sha256 cxx cxx-sha256)
    string(TOUPPER "${option}" setting)
    string(REPLACE "-" "_" setting "${setting}")
    set(value "$ENV{PIPELANG_COMPILER_BENCHMARK_${setting}}")
    if(NOT value STREQUAL "")
        list(APPEND arguments "--${option}" "${value}")
    endif()
endforeach()

if("$ENV{PIPELANG_COMPILER_BENCHMARK_LINUX_SHARED_RUNTIME}")
    list(APPEND arguments --linux-shared-runtime)
endif()

# Claim the output before containment can publish any evidence there.
execute_process(
    COMMAND "${benchmark}" --reserve-output "${output}"
    COMMAND_ERROR_IS_FATAL ANY
)
execute_process(
    COMMAND "${runner}" job --output "${output}/job" --estate "${output}" --timeout 900 --
        "${benchmark}" ${arguments}
    RESULT_VARIABLE result
)
if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Compiler benchmark failed (${result}). See ${output}/job.json and any benchmark receipt")
endif()

set(budgets "$ENV{PIPELANG_COMPILER_BENCHMARK_BUDGETS}")
if(NOT budgets STREQUAL "")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DRECEIPT=${output}/benchmark/receipt.json" "-DBUDGETS=${budgets}"
            -P "${CMAKE_CURRENT_LIST_DIR}/check-budgets.cmake"
        COMMAND_ERROR_IS_FATAL ANY
    )
endif()
message(STATUS "Compiler benchmark report: ${output}/benchmark/receipt.json")
