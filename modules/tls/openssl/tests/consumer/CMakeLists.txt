cmake_minimum_required(VERSION 3.21.1)
project(PipeLangTlsInstalledConsumer LANGUAGES CXX)
find_package(PipeLangTls 0.1.0 EXACT CONFIG REQUIRED)

add_executable(tls-stream-contract main.cpp)
target_link_libraries(tls-stream-contract PRIVATE PipeLang::Tls OpenSSL::SSL)
target_compile_options(tls-stream-contract PRIVATE -Wall -Wextra -Wpedantic -Werror)

# Exercise package admission against an altered archive before attempting to link.
get_target_property(provider_archive OpenSSL::SSL IMPORTED_LOCATION)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/provider-archive.txt" "${provider_archive}\n")

if(TARGET PipeLang::TlsByteStreams)
    target_link_libraries(tls-stream-contract PRIVATE PipeLang::TlsByteStreams)
    target_compile_definitions(tls-stream-contract PRIVATE PIPELANG_TLS_TEST_BYTE_STREAMS)
endif()
