# Record the same measured deadline in CTest and the direct native shard.
function(pipelang_linux_x64_test_deadline name normal_seconds sanitizer_seconds)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
        return()
    endif()
    if(PIPELANG_TESTING_SANITIZERS)
        set(seconds "${sanitizer_seconds}")
    else()
        set(seconds "${normal_seconds}")
    endif()
    set_tests_properties("${name}" PROPERTIES TIMEOUT "${seconds}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/test-timeouts/${name}.seconds"
        CONTENT "${seconds}\n")
endfunction()
