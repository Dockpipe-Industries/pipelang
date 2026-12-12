# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)
project(PipeLangRustlsBinding VERSION 0.1.0 LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|aarch64|arm64)$")
    message(FATAL_ERROR "The Rustls native binding requires Linux x64 or ARM64")
endif()

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
    set(binding_target linux-arm64)
else()
    set(binding_target linux-x64)
endif()

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
if(NOT TARGET PipeLang::ByteStreams)
    message(FATAL_ERROR "The Rustls native binding requires the installed PipeLang::ByteStreams SDK")
endif()

function(verify_input path expected)
    string(LENGTH "${expected}" length)
    if(NOT IS_ABSOLUTE "${path}" OR NOT EXISTS "${path}" OR IS_DIRECTORY "${path}" OR
       NOT length EQUAL 64 OR NOT expected MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "An absolute file and SHA-256 pin are required for ${path}")
    endif()
    file(SHA256 "${path}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "SHA-256 mismatch for ${path}")
    endif()
endfunction()

set(rustls_header "${PIPELANG_TLS_RUSTLS_PREFIX}/include/rustls.h")
set(rustls_archive "${PIPELANG_TLS_RUSTLS_PREFIX}/lib/librustls_ffi.a")
set(crypto_header "${PIPELANG_TLS_CRYPTO_PREFIX}/include/pipelang_crypto.h")
set(crypto_stream_header "${PIPELANG_TLS_CRYPTO_PREFIX}/include/pipelang_crypto_stream.h")
set(crypto_archive "${PIPELANG_TLS_CRYPTO_PREFIX}/lib/libpipelang_crypto.a")
verify_input("${rustls_header}" "${PIPELANG_TLS_RUSTLS_HEADER_SHA256}")
verify_input("${rustls_archive}" "${PIPELANG_TLS_RUSTLS_ARCHIVE_SHA256}")
verify_input("${crypto_header}" "${PIPELANG_TLS_CRYPTO_HEADER_SHA256}")
verify_input("${crypto_stream_header}" "${PIPELANG_TLS_CRYPTO_STREAM_HEADER_SHA256}")
verify_input("${crypto_archive}" "${PIPELANG_TLS_CRYPTO_ARCHIVE_SHA256}")

set(tls_directory "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_library(pipelang_tls_rustls_native STATIC
    ../../native-binding/Dependency.cpp
    "${tls_directory}/byte-streams/TlsByteStream.cpp"
    RustlsConfig.cpp
    TlsStream.cpp)
set_target_properties(pipelang_tls_rustls_native PROPERTIES CXX_EXTENSIONS OFF)
target_compile_features(pipelang_tls_rustls_native PRIVATE cxx_std_20)
target_compile_definitions(pipelang_tls_rustls_native PRIVATE DEFINE_AWS_LC_RS)
target_compile_options(pipelang_tls_rustls_native PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(pipelang_tls_rustls_native PRIVATE
    . "${tls_directory}/include" "${tls_directory}/byte-streams/include"
    "${PIPELANG_TLS_RUSTLS_PREFIX}/include" "${PIPELANG_TLS_CRYPTO_PREFIX}/include")
target_link_libraries(pipelang_tls_rustls_native PRIVATE PipeLang::ByteStreams)

set(dependency_destination lib/pipelang/tls-rustls)
configure_file(InstallManifest.cmake.in InstallManifest.cmake @ONLY)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/InstallManifest-$<CONFIG>.cmake"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/InstallManifest.cmake")
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallManifest-$<CONFIG>.cmake")
