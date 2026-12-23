cmake_minimum_required(VERSION 3.21.1)
project(PortableFileStreams LANGUAGES CXX)
find_package(PipeLangFileStreams 0.1.0 EXACT CONFIG REQUIRED)
if(PipeLangFileStreams_SDK_CRYPTO)
    set(entry Entry.pipe)
    if(WIN32)
        set(expected "ExclusiveOutputAdapter requires POSIX file operations")
    else()
        set(expected "ExclusiveOutputAdapter requires the separate CryptoStream package")
    endif()
    try_compile(accepted_output "${CMAKE_CURRENT_BINARY_DIR}/exclusive-output"
        "${CMAKE_CURRENT_SOURCE_DIR}/ExclusiveOutput.cpp"
        LINK_LIBRARIES PipeLang::FileStreams
        OUTPUT_VARIABLE output_log)
    if(accepted_output OR NOT output_log MATCHES "${expected}")
        message(FATAL_ERROR "Expected the installed output adapter to report its profile requirement: ${output_log}")
    endif()
else()
    set(entry CryptoEntry.pipe)
endif()
pipelang_add_model(portable_model
    PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    ENTRY "${entry}"
    NAMESPACE portable_io
    SOURCE_LIBRARIES "${PIPELANG_TEST_REFERENCES}"
    COMPILATION COMPILED
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_executable(portable-file-streams Main.cpp)
target_link_libraries(portable-file-streams PRIVATE portable_model PipeLang::FileStreams)
target_compile_features(portable-file-streams PRIVATE cxx_std_20)
target_compile_options(portable-file-streams PRIVATE -Wall -Wextra -Werror)
