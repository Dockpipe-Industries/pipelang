# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Compile the export host against the relocated SDK without a browser, network
# listener, font dependency or project checkout outside the isolated test.
function(test_entry_host)
    set(application "${repo}/sdk/pipeview/model/native/application")
    set(tests "${repo}/tests/native-values")
    set(runner runner.cpp)
    if(CMAKE_HOST_WIN32)
        set(runner runner_windows.cpp)
    endif()
    set(program "${work}/entry-host${suffix}")
    run_checked("${compiler}" -std=c++17 -DNOMINMAX "-I${sdk}/include"
        "-I${application}" "-I${tests}" "-I${repo}/src/native/third_party"
        "${tests}/Host.cpp" "${application}/${runner}" -o "${program}" ${native_options})
    run_checked("${program}")
    message(STATUS "Verified native route permissions, nesting and timeout cleanup on ${installed_target}")
endfunction()
test_entry_host()
