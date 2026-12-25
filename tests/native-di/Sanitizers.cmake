# LLVM-MinGW ships UBSan alone for Windows ARM64. Use the compiler target,
# since the architecture of the CMake process can differ from the compiler.
set(di_sanitizers address,undefined)
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpmachine
        OUTPUT_VARIABLE di_target OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    if(di_target MATCHES "^(aarch64|arm64)-")
        set(di_sanitizers undefined)
    endif()
endif()
message(STATUS "DI consumer sanitizer profile: ${di_sanitizers}")

# Match the Linux sanitizer controls' fixed executable layout. This applies
# only to the instrumented test consumers, never the installed SDK.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    add_link_options(-no-pie)
endif()
