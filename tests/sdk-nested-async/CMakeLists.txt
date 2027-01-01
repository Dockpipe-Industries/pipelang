cmake_minimum_required(VERSION 3.22)
project(NestedAsyncConsumer LANGUAGES CXX)
find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
if(NOT PipeLangModel_MANIFEST_SHA256 STREQUAL EXPECTED_SDK)
    message(FATAL_ERROR "Wrong installed SDK")
endif()
if(NOT CMAKE_CROSSCOMPILING OR NOT CMAKE_SYSTEM_NAME STREQUAL "Linux"
        OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL EXPECTED_PROCESSOR
        OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "Expected the selected GNU Linux cross toolchain")
endif()

pipelang_add_model(scaling_model
    PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    ENTRY Scaling.pipe
    NAMESPACE scaling
    COMPILATION COMPILED
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")

add_executable(scaling Consumer.cpp)
target_link_libraries(scaling PRIVATE scaling_model)
target_compile_options(scaling PRIVATE -Wall -Wextra -Werror)
target_link_options(scaling PRIVATE -static -fuse-ld=lld
    "LINKER:--why-extract=${CMAKE_CURRENT_BINARY_DIR}/extraction.tsv")
