cmake_minimum_required(VERSION 3.21.1)
project(PipeLangTlsInstalledConsumer LANGUAGES CXX)
if(TLS_CHECK_MISSING_OPENSSL)
    set(OPENSSL_USE_STATIC_LIBS FALSE)
    set(CMAKE_DISABLE_FIND_PACKAGE_OpenSSL TRUE)
    find_package(PipeLangTls 0.1.0 EXACT CONFIG QUIET)
    if(PipeLangTls_FOUND OR OPENSSL_USE_STATIC_LIBS OR
       NOT PipeLangTls_NOT_FOUND_MESSAGE MATCHES "requires OpenSSL")
        message(FATAL_ERROR "Optional TLS dependency lookup changed the caller's OpenSSL configuration")
    endif()
    return()
endif()

if(DEFINED TLS_TEST_RELEASE_ARCHIVE)
    set(OPENSSL_USE_STATIC_LIBS TRUE)
    find_package(OpenSSL MODULE REQUIRED COMPONENTS SSL Crypto)
    set_property(TARGET OpenSSL::SSL PROPERTY IMPORTED_LOCATION_PROBE "${TLS_TEST_RELEASE_ARCHIVE}")
    set_property(TARGET OpenSSL::SSL PROPERTY MAP_IMPORTED_CONFIG_RELEASE PROBE)
endif()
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
