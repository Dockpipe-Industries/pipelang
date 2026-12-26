cmake_minimum_required(VERSION 3.21.1)
project(PipeLangCryptoStream VERSION 0.1.0 LANGUAGES CXX)

include("${CMAKE_CURRENT_SOURCE_DIR}/../NativeProviderTarget.cmake")
pipelang_provider_target(crypto_native_target crypto_provider_target)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

foreach(install_directory IN ITEMS CMAKE_INSTALL_INCLUDEDIR CMAKE_INSTALL_LIBDIR CMAKE_INSTALL_DATADIR)
    if("${${install_directory}}" STREQUAL "" OR IS_ABSOLUTE "${${install_directory}}" OR
            "${${install_directory}}" MATCHES "(^|/)[.]([.])?(/|$)")
        message(FATAL_ERROR "${install_directory} must stay relative to the CryptoStream install prefix")
    endif()
endforeach()

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
find_package(Threads REQUIRED)

configure_file(cmake/CheckInstallPrefix.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/CheckInstallPrefix.cmake" @ONLY)
include("${CMAKE_CURRENT_BINARY_DIR}/CheckInstallPrefix.cmake")

foreach(required IN ITEMS PIPELANG_CORE_MANIFEST_SHA256 PIPELANG_CRYPTO_PROVIDER_PREFIX
        PIPELANG_CRYPTO_PROVIDER_LIBRARY_SHA256 PIPELANG_CRYPTO_PROVIDER_HEADER_SHA256
        PIPELANG_CRYPTO_PROVIDER_LOCK_SHA256 PIPELANG_CRYPTO_PROVIDER_RECEIPT
        PIPELANG_CRYPTO_PROVIDER_RECEIPT_SHA256)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "Explicit ${required} is required; no dependency acquisition is performed")
    endif()
endforeach()

foreach(required_path IN ITEMS PIPELANG_CRYPTO_PROVIDER_PREFIX PIPELANG_CRYPTO_PROVIDER_RECEIPT)
    if(NOT IS_ABSOLUTE "${${required_path}}")
        message(FATAL_ERROR "${required_path} must select an explicit absolute path")
    endif()
endforeach()

if(NOT PipeLangModel_MANIFEST_SHA256 STREQUAL PIPELANG_CORE_MANIFEST_SHA256)
    message(FATAL_ERROR "Selected exact core SDK manifest differs from its explicit pin")
endif()

execute_process(COMMAND "${PipeLangModel_GENERATOR}" verify
    --prefix "${PipeLangModel_SDK_PREFIX}" --manifest "${PipeLangModel_MANIFEST}"
    --sha256 "${PIPELANG_CORE_MANIFEST_SHA256}" RESULT_VARIABLE core_status)
if(NOT core_status EQUAL 0)
    message(FATAL_ERROR "Selected exact installed core SDK failed content verification")
endif()

set(provider_library "${PIPELANG_CRYPTO_PROVIDER_PREFIX}/lib/libpipelang_crypto.a")
set(provider_header "${PIPELANG_CRYPTO_PROVIDER_PREFIX}/include/pipelang_crypto_stream.h")
set(provider_lock "${PIPELANG_CRYPTO_PROVIDER_PREFIX}/Cargo.lock")
foreach(kind IN ITEMS LIBRARY HEADER LOCK RECEIPT)
    string(TOLOWER "${kind}" lower_kind)
    if(kind STREQUAL "RECEIPT")
        set(selected_file "${PIPELANG_CRYPTO_PROVIDER_RECEIPT}")
    else()
        set(selected_file "${provider_${lower_kind}}")
    endif()

    file(SHA256 "${selected_file}" selected_sha256)
    if(NOT selected_sha256 STREQUAL PIPELANG_CRYPTO_PROVIDER_${kind}_SHA256)
        message(FATAL_ERROR "Exact selected maintained provider ${kind} mismatch")
    endif()
endforeach()

file(READ "${PIPELANG_CRYPTO_PROVIDER_RECEIPT}" provider_receipt)
string(JSON receipt_artifact GET "${provider_receipt}" artifact_sha256)
string(JSON receipt_lock GET "${provider_receipt}" lock_sha256)
string(JSON receipt_target GET "${provider_receipt}" target)
if(NOT receipt_artifact STREQUAL PIPELANG_CRYPTO_PROVIDER_LIBRARY_SHA256 OR
        NOT receipt_lock STREQUAL PIPELANG_CRYPTO_PROVIDER_LOCK_SHA256 OR
        NOT receipt_target STREQUAL crypto_provider_target)
    message(FATAL_ERROR "Maintained provider receipt disagrees with selected artifact, lock or platform")
endif()

add_library(PipeLangCryptoStreamProvider STATIC IMPORTED GLOBAL)
set_target_properties(PipeLangCryptoStreamProvider PROPERTIES IMPORTED_LOCATION "${provider_library}")
add_library(pipelang_crypto_stream INTERFACE)
add_library(PipeLang::CryptoStream ALIAS pipelang_crypto_stream)
set_target_properties(pipelang_crypto_stream PROPERTIES EXPORT_NAME CryptoStream)
target_compile_features(pipelang_crypto_stream INTERFACE cxx_std_20)
target_include_directories(pipelang_crypto_stream INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
    "$<BUILD_INTERFACE:${PIPELANG_CRYPTO_PROVIDER_PREFIX}/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
set(provider_system_libraries ${CMAKE_DL_LIBS} m)
if(WIN32)
    set(provider_system_libraries ws2_32 userenv advapi32 ntdll bcrypt bcryptprimitives synchronization)
endif()
target_link_libraries(pipelang_crypto_stream INTERFACE PipeLang::ModelRuntime
    PipeLangCryptoStreamProvider Threads::Threads ${provider_system_libraries})

set(package_share "${CMAKE_INSTALL_DATADIR}/pipelang-crypto-stream")
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/library/library.json" crypto_library_sha256)
# Recheck the actual install invocation's prefix before the first payload write,
# including --prefix overrides and an effective DESTDIR destination.
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/CheckInstallPrefix.cmake")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../NativeProviderTarget.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/PipeLangCryptoStream")
install(TARGETS pipelang_crypto_stream EXPORT PipeLangCryptoStreamTargets)
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(FILES "${provider_header}" DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
install(FILES "${provider_library}" DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RENAME libpipelang_crypto_stream_provider.a)
install(DIRECTORY library/ DESTINATION "${package_share}/library")
install(FILES "${provider_lock}" DESTINATION "${package_share}/provider")
install(FILES "${PIPELANG_CRYPTO_PROVIDER_RECEIPT}" DESTINATION "${package_share}/provider"
    RENAME build-receipt.json)
install(FILES README.md DESTINATION "${package_share}")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/../../LICENSE" DESTINATION "${package_share}")

configure_package_config_file(cmake/PipeLangCryptoStreamConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangCryptoStreamConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/PipeLangCryptoStream")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/PipeLangCryptoStreamConfigVersion.cmake"
    VERSION 0.1.0 COMPATIBILITY ExactVersion)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/PipeLangCryptoStreamConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangCryptoStreamConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/PipeLangCryptoStream")
install(EXPORT PipeLangCryptoStreamTargets NAMESPACE PipeLang::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/PipeLangCryptoStream")

option(PIPELANG_CRYPTO_WITH_NATIVE_BINDING "Build the standalone PipeLang SHA-256 binding" OFF)
if(PIPELANG_CRYPTO_WITH_NATIVE_BINDING)
    add_library(pipelang_crypto_native STATIC native-binding/Dependency.cpp)
    target_compile_features(pipelang_crypto_native PRIVATE cxx_std_20)
    target_include_directories(pipelang_crypto_native PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../crypto/include")
    target_link_libraries(pipelang_crypto_native PRIVATE PipeLang::CryptoStream)
    set(standalone_input "${CMAKE_CURRENT_BINARY_DIR}/standalone-provider-input.a")
    configure_file("${provider_library}" "${standalone_input}" COPYONLY)
    file(SHA256 "${standalone_input}" standalone_input_sha256)
    if(NOT standalone_input_sha256 STREQUAL PIPELANG_CRYPTO_PROVIDER_LIBRARY_SHA256)
        message(FATAL_ERROR "Standalone provider snapshot differs from its explicit pin")
    endif()

    # The direct-native linker rejects diagnostics. Rust's full staticlib can
    # pull unrelated std objects into the final link and trigger glibc's
    # static DNS/account lookup warnings. Retain the maintained ABI roots in
    # a relocatable object before admitting it to the standalone link.
    set(standalone_provider "${CMAKE_CURRENT_BINARY_DIR}/libpipelang_crypto_standalone_provider.a")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(standalone_object "${CMAKE_CURRENT_BINARY_DIR}/pipelang_crypto_standalone_provider.o")
        add_custom_command(OUTPUT "${standalone_provider}"
            BYPRODUCTS "${standalone_object}"
            COMMAND "${CMAKE_LINKER}" -r --gc-sections
                -u pipelang_crypto_abi_version -u pipelang_crypto_v1_sha256
                -u pipelang_crypto_stream_abi_version -u pipelang_crypto_stream_v2_owner_create
                -u pipelang_crypto_stream_v2_owner_close -u pipelang_crypto_stream_v2_begin
                -u pipelang_crypto_stream_v2_update -u pipelang_crypto_stream_v2_finish
                "${standalone_input}" -o "${standalone_object}"
            COMMAND "${CMAKE_AR}" rcs "${standalone_provider}" "${standalone_object}"
            DEPENDS "${standalone_input}"
            VERBATIM)
        add_custom_target(pipelang_crypto_standalone_provider ALL DEPENDS "${standalone_provider}")
    else()
        # The native Mach-O and COFF linkers select archive members themselves.
        configure_file("${standalone_input}" "${standalone_provider}" COPYONLY)
    endif()
    install(FILES "${standalone_provider}" DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(TARGETS pipelang_crypto_native ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
    install(DIRECTORY standalone/ DESTINATION "${package_share}/standalone")
    configure_file(cmake/InstallNativeManifest.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/InstallNativeManifest.cmake" @ONLY)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallNativeManifest.cmake")
endif()

configure_file(cmake/InstallManifest.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/InstallManifest.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallManifest.cmake")
