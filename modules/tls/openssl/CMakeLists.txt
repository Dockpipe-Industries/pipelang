cmake_minimum_required(VERSION 3.21.1)
project(PipeLangTls VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
if(NOT TARGET PipeLang::ModelRuntime)
    find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
endif()

set(PIPELANG_TLS_OPENSSL_VERSION "3.5.10" CACHE STRING "Exact OpenSSL version admitted for the TLS SDK")
set(PIPELANG_TLS_OPENSSL_SSL_SHA256 "" CACHE STRING "Pinned digest of the static libssl archive")
set(PIPELANG_TLS_OPENSSL_CRYPTO_SHA256 "" CACHE STRING "Pinned digest of the static libcrypto archive")
set(OPENSSL_USE_STATIC_LIBS TRUE)
find_package(OpenSSL "${PIPELANG_TLS_OPENSSL_VERSION}" EXACT MODULE REQUIRED COMPONENTS SSL Crypto)
include(cmake/VerifyProvider.cmake)
_pipelang_tls_verify_provider(OpenSSL::SSL "${PIPELANG_TLS_OPENSSL_SSL_SHA256}")
_pipelang_tls_verify_provider(OpenSSL::Crypto "${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256}")

add_library(pipelang_tls STATIC src/Credentials.cpp src/TlsStream.cpp)
add_library(PipeLang::Tls ALIAS pipelang_tls)
set_target_properties(pipelang_tls PROPERTIES EXPORT_NAME Tls CXX_EXTENSIONS OFF)
target_compile_features(pipelang_tls PUBLIC cxx_std_20)
target_compile_options(pipelang_tls PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(pipelang_tls PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_link_libraries(pipelang_tls PUBLIC PipeLang::ModelRuntime PRIVATE OpenSSL::SSL OpenSSL::Crypto)

option(PIPELANG_TLS_WITH_BYTE_STREAMS "Install the adapter for the PipeLang ByteStreams SDK" OFF)
if(PIPELANG_TLS_WITH_BYTE_STREAMS)
    if(NOT TARGET PipeLang::ByteStreams)
        message(FATAL_ERROR "The TLS stream adapter requires an installed PipeLang::ByteStreams SDK")
    endif()
    add_library(pipelang_tls_byte_streams STATIC ../byte-streams/TlsByteStream.cpp)
    add_library(PipeLang::TlsByteStreams ALIAS pipelang_tls_byte_streams)
    set_target_properties(pipelang_tls_byte_streams PROPERTIES EXPORT_NAME TlsByteStreams CXX_EXTENSIONS OFF)
    target_compile_options(pipelang_tls_byte_streams PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_include_directories(pipelang_tls_byte_streams PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../byte-streams/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(pipelang_tls_byte_streams PUBLIC PipeLang::Tls PipeLang::ByteStreams)
    install(DIRECTORY ../byte-streams/include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
    install(TARGETS pipelang_tls_byte_streams EXPORT PipeLangTlsTargets)
endif()

set(tls_cmake_directory "${CMAKE_INSTALL_LIBDIR}/cmake/PipeLangTls")
configure_package_config_file(cmake/PipeLangTlsConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangTlsConfig.cmake"
    INSTALL_DESTINATION "${tls_cmake_directory}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/PipeLangTlsConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY ExactVersion)
install(DIRECTORY ../include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(TARGETS pipelang_tls EXPORT PipeLangTlsTargets)
install(EXPORT PipeLangTlsTargets NAMESPACE PipeLang:: DESTINATION "${tls_cmake_directory}")
install(FILES cmake/VerifyProvider.cmake "${CMAKE_CURRENT_BINARY_DIR}/PipeLangTlsConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangTlsConfigVersion.cmake" DESTINATION "${tls_cmake_directory}")

option(PIPELANG_TLS_WITH_NATIVE_BINDING "Install the ordinary PipeLang native dependency archive" OFF)
if(PIPELANG_TLS_WITH_NATIVE_BINDING)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|aarch64|arm64)$")
        message(FATAL_ERROR "The TLS native binding requires Linux x64 or ARM64")
    endif()
    if(NOT PIPELANG_TLS_WITH_BYTE_STREAMS)
        message(FATAL_ERROR "The TLS native binding requires the ByteStreams adapter")
    endif()
    add_library(pipelang_tls_native STATIC ../native-binding/Dependency.cpp)
    set_target_properties(pipelang_tls_native PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(pipelang_tls_native PRIVATE -Wall -Wextra -Wpedantic -Werror)
    target_include_directories(pipelang_tls_native PRIVATE native-binding)
    target_link_libraries(pipelang_tls_native PRIVATE PipeLang::TlsByteStreams OpenSSL::Crypto)
    install(TARGETS pipelang_tls_native ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
