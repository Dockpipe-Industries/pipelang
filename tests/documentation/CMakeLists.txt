cmake_minimum_required(VERSION 3.21.1)
project(PipeLangDocumentationConsumer LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
set(references "${CMAKE_CURRENT_BINARY_DIR}/libraries.json")
file(WRITE "${references}"
    "{\"protocol\":\"pipelang.source-library-references.v1\",\"libraries\":["
    "{\"sdk_library\":\"PipeLang.Documentation\",\"sdk_manifest_sha256\":\"${PipeLangModel_MANIFEST_SHA256}\"},"
    "{\"sdk_library\":\"PipeLang.Json\",\"sdk_manifest_sha256\":\"${PipeLangModel_MANIFEST_SHA256}\"}]}\n")
pipelang_add_model(documentation_model
    PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    ENTRY Consumer.pipe
    SOURCE_LIBRARIES "${references}"
    COMPILATION COMPILED
    NAMESPACE documentation_consumer
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_executable(documentation_consumer Main.cpp)
target_link_libraries(documentation_consumer PRIVATE documentation_model PipeLang::JsonReader)
if(MINGW)
    target_link_options(documentation_consumer PRIVATE -static)
endif()
