cmake_minimum_required(VERSION 3.21.1)
project(PipeLangModel VERSION 0.1.0 LANGUAGES C CXX)

include(cmake/NativeCompilerProfile.cmake)
include(cmake/PipeLangModelCompileResources.cmake)
set(PipeLangModel_CXX_RESOURCE_PROFILE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/compiler-profiles")
_pipelang_model_resolve_cxx_resource_profile(cxx_resource_profile cxx_resource_response
    cxx_resource_digest cxx_resource_dependency)
if(cxx_resource_profile STREQUAL "gnu-conservative-gc")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:@${cxx_resource_response}>")
endif()
message(STATUS "PipeLang CXX resource profile: ${cxx_resource_profile}")
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
find_package(Threads REQUIRED)
option(PIPELANG_BUILD_LINUX_SHARED_RUNTIME "Build the opt-in Linux host-ABI application runtime" OFF)
get_filename_component(PIPELANG_MODEL_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/model-compiler"
    "${CMAKE_CURRENT_BINARY_DIR}/model-compiler")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/model-view-compiler"
    "${CMAKE_CURRENT_BINARY_DIR}/model-view-compiler")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/support/hash"
    "${CMAKE_CURRENT_BINARY_DIR}/toolchain-hash")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/sdk-tools"
    "${CMAKE_CURRENT_BINARY_DIR}/sdk-tools")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/containedexec"
    "${CMAKE_CURRENT_BINARY_DIR}/containedexec")
if(PIPELANG_BUILD_SDK_TOOL_TESTS)
    add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/compiler-benchmark"
        "${CMAKE_CURRENT_BINARY_DIR}/compiler-benchmark")
endif()
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/legacy-compiler"
    "${CMAKE_CURRENT_BINARY_DIR}/legacy-compiler")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/lexer"
    "${CMAKE_CURRENT_BINARY_DIR}/lexer")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/view-parser"
    "${CMAKE_CURRENT_BINARY_DIR}/view-parser")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/cpp-emitter"
    "${CMAKE_CURRENT_BINARY_DIR}/cpp-emitter")
add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/src/native/scalar-compiler"
    "${CMAKE_CURRENT_BINARY_DIR}/scalar-compiler")

add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/modules/json"
    "${CMAKE_CURRENT_BINARY_DIR}/json")

add_library(pipelang_model_runtime INTERFACE)
add_library(PipeLang::ModelRuntime ALIAS pipelang_model_runtime)
set_target_properties(pipelang_model_runtime PROPERTIES EXPORT_NAME ModelRuntime
    INTERFACE_PIPELANG_RUNTIME_LINKAGE HEADER_ONLY
    COMPATIBLE_INTERFACE_STRING "PIPELANG_RUNTIME_SDK;PIPELANG_RUNTIME_LINKAGE")
target_compile_features(pipelang_model_runtime INTERFACE cxx_std_20)
target_link_libraries(pipelang_model_runtime INTERFACE Threads::Threads)
if(PIPELANG_BUILD_NATIVE_OBJECT_PROOF AND
    ((CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|aarch64|arm64|riscv64)$") OR
     (WIN32 AND MINGW AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|aarch64|arm64|ARM64)$") OR
     (CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND
      (CMAKE_OSX_ARCHITECTURES MATCHES "^(arm64|x86_64)$" OR
       (NOT CMAKE_OSX_ARCHITECTURES AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|x86_64)$")))))
    if(APPLE OR WIN32)
        add_library(pipelang_native_app_entry OBJECT native/src/native_app_entry.cpp)
        target_compile_features(pipelang_native_app_entry PRIVATE cxx_std_20)
    endif()
    add_library(pipelang_native_app_runtime STATIC
        native/src/native_app_runtime.cpp native/src/native_app_launcher.cpp
        native/src/native_host.cpp native/src/native_host_value.cpp native/src/native_composition.cpp
        native/src/NativeAtomics.cpp native/src/NativeBytes.cpp native/src/NativeConcurrentDictionaries.cpp
        native/src/NativeConcurrentSequences.cpp native/src/NativeDictionaries.cpp
        native/src/NativeFileInput.cpp native/src/NativeFileOutput.cpp
        native/src/NativeFloating.cpp native/src/NativeJsonServices.cpp native/src/NativeParallel.cpp native/src/NativeReceiverStorage.cpp
        $<IF:$<BOOL:${WIN32}>,native/src/NativeProcessWindows.cpp,native/src/NativeProcess.cpp>
        native/src/NativeTcp.cpp native/src/NativeTcpDependency.cpp native/src/NativeDependencyResources.cpp
        native/src/NativeSequences.cpp
        $<IF:$<BOOL:${WIN32}>,native/src/NativeWorkspaceWindows.cpp,native/src/NativeWorkspace.cpp>
        $<TARGET_OBJECTS:pipelang_json_objects>)
    target_link_libraries(pipelang_native_app_runtime PRIVATE PipeLang::ModelRuntime)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # The shipped Linux application profile admits Process calls.
        # The shared variant uses these same objects.
        target_compile_definitions(pipelang_native_app_runtime PRIVATE PIPELANG_REQUIRE_LINUX_PROCESS)
    endif()
    if(WIN32)
        target_link_libraries(pipelang_native_app_runtime PRIVATE ws2_32 advapi32 bcrypt ntdll)
    endif()
    target_include_directories(pipelang_native_app_runtime PRIVATE "${PIPELANG_MODEL_SOURCE_ROOT}/modules/json/include")
    set_target_properties(pipelang_native_app_runtime PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(pipelang_native_app_runtime PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if((CMAKE_SYSTEM_NAME STREQUAL "Linux" OR (WIN32 AND MINGW)) AND
       CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        target_compile_options(pipelang_native_app_runtime PRIVATE -ffunction-sections -fdata-sections)
    elseif(APPLE)
        target_compile_options(pipelang_native_app_entry PRIVATE -mmacosx-version-min=11.0)
        target_compile_options(pipelang_native_app_runtime PRIVATE -mmacosx-version-min=11.0)
        target_compile_options(pipelang_json_objects PRIVATE -mmacosx-version-min=11.0)
    endif()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/native-app-runtime-compiler"
        CONTENT "${CMAKE_CXX_COMPILER}\n")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/native-app-runtime-compiler-id"
        CONTENT "${CMAKE_CXX_COMPILER_ID}\n")
endif()
if(TARGET pipelang_native_app_runtime AND (APPLE OR WIN32))
    target_sources(pipelang_native_app_runtime PRIVATE $<TARGET_OBJECTS:pipelang_native_app_entry>)
    include(native/DesktopRuntime.cmake)
endif()
if(PIPELANG_BUILD_LINUX_SHARED_RUNTIME)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT TARGET pipelang_native_app_runtime OR
        NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        message(FATAL_ERROR "The shared application runtime requires the Linux GNU-compatible native toolchain")
    endif()
    set_target_properties(pipelang_native_app_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(pipelang_native_app_runtime_shared SHARED
        $<TARGET_OBJECTS:pipelang_native_app_runtime> $<TARGET_OBJECTS:pipelang_json_objects>)
    target_link_libraries(pipelang_native_app_runtime_shared PRIVATE Threads::Threads)
    set(runtime_exports "${CMAKE_CURRENT_SOURCE_DIR}/native/native-app-runtime.exports")
    target_link_options(pipelang_native_app_runtime_shared PRIVATE
        "LINKER:--version-script,${runtime_exports}" "LINKER:--gc-sections,-z,noexecstack,-z,relro")
    set_target_properties(pipelang_native_app_runtime_shared PROPERTIES
        LINKER_LANGUAGE CXX OUTPUT_NAME pipelang_native_app_runtime SOVERSION 19 LINK_DEPENDS "${runtime_exports}")
endif()
target_include_directories(pipelang_model_runtime INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/native/include>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

add_library(pipelang_byte_streams STATIC
    native/src/ByteStream.cpp native/src/RegularFileByteSource.cpp)
add_library(PipeLang::ByteStreams ALIAS pipelang_byte_streams)
set_target_properties(pipelang_byte_streams PROPERTIES EXPORT_NAME ByteStreams CXX_EXTENSIONS OFF)
target_link_libraries(pipelang_byte_streams PUBLIC PipeLang::ModelRuntime)
target_compile_options(pipelang_byte_streams PRIVATE -Wall -Wextra -Wpedantic -Werror)
if(APPLE)
    # Installed providers link this archive alongside the native app runtime.
    target_compile_options(pipelang_byte_streams PRIVATE -mmacosx-version-min=11.0)
endif()

# Keep the stream archive under the existing manifested SDK data root.
install(TARGETS pipelang_byte_streams EXPORT PipeLangModelTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/native/byte-streams")

install(TARGETS pipelang_model_runtime EXPORT PipeLangModelTargets)
install(TARGETS pipelang-data RUNTIME DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/native-application")
install(TARGETS pipelang-modelc pipelang-model-viewc pipelang-sdk-tool pipelang-contained pipelang-native pipelang
    pipelang-cpp-lexer pipelang-cpp-view-parser pipelang-cpp-emitter
    pipelang-native-cpp
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
set(model_native_application_directory "${CMAKE_INSTALL_DATADIR}/pipelang-model/native-application")
set(model_installed_object_compiler "")
set(model_installed_application_runtime "")
set(model_native_compiler_relative "")
if(TARGET pipelang-objectc)
    install(TARGETS pipelang-objectc RUNTIME DESTINATION "${model_native_application_directory}")
    set(model_installed_object_compiler "${model_native_application_directory}/pipelang-objectc${CMAKE_EXECUTABLE_SUFFIX}")
    file(RELATIVE_PATH model_native_compiler_relative "${CMAKE_INSTALL_FULL_BINDIR}"
        "${CMAKE_INSTALL_FULL_DATADIR}/pipelang-model/native-application/pipelang-objectc${CMAKE_EXECUTABLE_SUFFIX}")
endif()
target_compile_definitions(pipelang PRIVATE PIPELANG_NATIVE_BUILD_COMMAND
    "PIPELANG_NATIVE_OBJECT_COMPILER_RELATIVE_PATH=\"${model_native_compiler_relative}\"")
if(TARGET pipelang_native_app_runtime)
    set(sdk_processor "${CMAKE_SYSTEM_PROCESSOR}")
    if(APPLE AND CMAKE_OSX_ARCHITECTURES)
        set(sdk_processor "${CMAKE_OSX_ARCHITECTURES}")
    endif()
    if(sdk_processor MATCHES "^(arm64|ARM64|aarch64)$")
        set(sdk_architecture arm64)
    elseif(sdk_processor MATCHES "^(x86_64|AMD64)$")
        set(sdk_architecture x64)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND sdk_processor STREQUAL "riscv64")
        set(sdk_architecture rv64gc-hosted)
    else()
        message(FATAL_ERROR "Unsupported SDK architecture: ${sdk_processor}")
    endif()
    if(APPLE)
        set(sdk_native_target "macos-${sdk_architecture}")
    elseif(WIN32)
        set(sdk_native_target "windows-${sdk_architecture}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(sdk_native_target "linux-${sdk_architecture}")
    else()
        message(FATAL_ERROR "Unsupported SDK host: ${CMAKE_SYSTEM_NAME}")
    endif()
    include("${PIPELANG_MODEL_SOURCE_ROOT}/modules/crypto-stream/cmake/SdkProvider.cmake")
    install(TARGETS pipelang_native_app_runtime ARCHIVE DESTINATION "${model_native_application_directory}")
    set(model_installed_application_runtime
        "${model_native_application_directory}/${CMAKE_STATIC_LIBRARY_PREFIX}pipelang_native_app_runtime${CMAKE_STATIC_LIBRARY_SUFFIX}")
endif()
if(TARGET pipelang_desktop_runtime)
    configure_file(native/StageDesktopRuntime.cmake.in StageDesktopRuntime.cmake @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/StageDesktopRuntime.cmake" native/NativeMachine.cmake
        DESTINATION "${model_native_application_directory}")
    install(TARGETS pipelang_desktop_runtime pipelang_desktop_entry
        LIBRARY DESTINATION "${model_native_application_directory}" NAMELINK_SKIP
        RUNTIME DESTINATION "${model_native_application_directory}"
        ARCHIVE DESTINATION "${model_native_application_directory}")
endif()
if(TARGET pipelang_native_app_runtime_shared)
    install(TARGETS pipelang_native_app_runtime_shared
        LIBRARY DESTINATION "${model_native_application_directory}" NAMELINK_SKIP)
endif()
install(DIRECTORY native/include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    PATTERN "dependency_v1.h" EXCLUDE)
install(FILES native/include/pipelang/native/dependency_v1.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/pipelang/native"
    COMPONENT PipeLangNativeExecutable)
install(FILES native/forms/Draw.pipe native/forms/Window.pipe native/forms/Window.h
    native/forms/Input.pipe native/forms/Wayland.pipe native/forms/Wayland.h
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/native-forms")

install(FILES native/src/NativeProcess.hpp native/src/NativeDependencyResources.hpp
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/pipelang/native/detail")
install(FILES native/src/task_scope.cpp native/src/object_domain.cpp
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/native-runtime"
    COMPONENT PipeLangNativeRuntimeSources)
install(FILES compiler-profiles/gnu-conservative-gc.rsp
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/compiler-profiles"
    COMPONENT PipeLangCompilerProfiles)
install(DIRECTORY "${PIPELANG_MODEL_SOURCE_ROOT}/sdk/libraries/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/libraries"
    COMPONENT PipeLangSourceLibraries)
install(FILES
    "${PIPELANG_MODEL_SOURCE_ROOT}/tooling/packages/trust/pipelang-production.pem"
    "${PIPELANG_MODEL_SOURCE_ROOT}/tooling/packages/trust/pipelang-staging.pem"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/trust"
    COMPONENT PipeLangSourceLibraries)
install(FILES "${PIPELANG_MODEL_SOURCE_ROOT}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses" RENAME LICENSE)
if(EXISTS "${PIPELANG_MODEL_SOURCE_ROOT}/NOTICE")
    install(FILES "${PIPELANG_MODEL_SOURCE_ROOT}/NOTICE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses")
endif()
install(FILES "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/nlohmann/LICENSE.MIT"
    "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/nlohmann/PROVENANCE.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses/nlohmann-json")
install(FILES "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/tf-psa-crypto/LICENSE"
    "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/tf-psa-crypto/PROVENANCE.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses/tf-psa-crypto")
install(FILES "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/yaml-cpp/LICENSE"
    "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/yaml-cpp/PROVENANCE.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses/yaml-cpp")
install(FILES "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/yaml-cpp/src/contrib/dragonbox.h"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses/yaml-cpp")

if(PIPELANG_NATIVE_COMPILER_PROFILE STREQUAL "windows-clang-mingw")
    install(DIRECTORY "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/windows-runtime/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model/licenses/windows-runtime")
endif()

set(model_cmake_directory "${CMAKE_INSTALL_LIBDIR}/cmake/PipeLangModel")
configure_package_config_file(cmake/PipeLangModelConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelConfig.cmake"
    INSTALL_DESTINATION "${model_cmake_directory}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY ExactVersion ARCH_INDEPENDENT)
install(EXPORT PipeLangModelTargets NAMESPACE PipeLang:: DESTINATION "${model_cmake_directory}")
configure_file(cmake/PipeLangModelBindings.cmake
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelBindings.cmake" @ONLY)
configure_file(cmake/PipeLangModelRuntime.cmake
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelRuntime.cmake" COPYONLY)
configure_file(cmake/PipeLangModelCompileResources.cmake
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelCompileResources.cmake" COPYONLY)
install(FILES cmake/PipeLangNativeForm.cmake
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelConfigVersion.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelBindings.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelRuntime.cmake" DESTINATION "${model_cmake_directory}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/PipeLangModelCompileResources.cmake"
    DESTINATION "${model_cmake_directory}"
    COMPONENT PipeLangCompilerProfiles)
install(FILES cmake/PipeLangInstalledCrypto.cmake DESTINATION "${model_cmake_directory}")
install(FILES cmake/PipeLangNativeExecutable.cmake
    DESTINATION "${model_cmake_directory}"
    COMPONENT PipeLangNativeExecutable)

configure_file(cmake/NativeToolchain.json.in "${CMAKE_CURRENT_BINARY_DIR}/native-toolchain.json" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/native-toolchain.json"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-model")

add_subdirectory("${PIPELANG_MODEL_SOURCE_ROOT}/sdk/native-dependencies"
    "${CMAKE_CURRENT_BINARY_DIR}/native-dependencies")

# Run last so the receipt covers the actual installed binaries and configuration.
configure_file(cmake/InstallModelManifest.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/InstallModelManifest.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallModelManifest.cmake")

# Cross qualification needs the target archive without executing target tools during install.
set(build_package_provider OFF)
if(TARGET pipelang-objectc AND TARGET pipelang_native_app_runtime AND NOT CMAKE_CROSSCOMPILING)
    set(build_package_provider ON)
elseif(TARGET pipelang-objectc AND CMAKE_CROSSCOMPILING AND
       CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "riscv64")
    set(build_package_provider ON)
endif()
if(build_package_provider)
    add_library(pipelang_platform STATIC
        "${PIPELANG_MODEL_SOURCE_ROOT}/modules/platform/native-binding/Platform.cpp"
        $<TARGET_OBJECTS:pipelang_toolchain_sha256>)
    target_compile_features(pipelang_platform PRIVATE cxx_std_20)
    target_compile_definitions(pipelang_platform PRIVATE PIPELANG_APPLICATION_PROVIDER)
    target_include_directories(pipelang_platform PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/native/include"
        "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/support/hash")
    if(APPLE)
        target_compile_options(pipelang_platform PRIVATE -mmacosx-version-min=11.0)
        target_compile_options(pipelang_toolchain_sha256 PRIVATE -mmacosx-version-min=11.0)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_options(pipelang_platform PRIVATE -ffunction-sections -fdata-sections)
    endif()

    if(CMAKE_CROSSCOMPILING)
        set_target_properties(pipelang_platform PROPERTIES EXCLUDE_FROM_ALL TRUE)
    endif()
endif()

# Bootstrap the self-hosted client against the installed SDK, then seal the
# inventory again so consumers verify the actual packaged binary as well.
if(build_package_provider AND NOT CMAKE_CROSSCOMPILING)
    configure_file(cmake/InstallPackageClient.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/InstallPackageClient.cmake" @ONLY)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallPackageClient.cmake")
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallModelManifest.cmake")
endif()

pipelang_native_finalize("${CMAKE_CURRENT_SOURCE_DIR}")
