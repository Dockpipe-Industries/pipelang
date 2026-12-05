# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.21.1)
project(PipeLangOpenApi VERSION 0.1.0 LANGUAGES C CXX)
include("../../sdk/pipeview/model/cmake/NativeCompilerProfile.cmake")

set(support "${CMAKE_CURRENT_SOURCE_DIR}/../../src/native/support")
add_subdirectory("${support}/hash" hash)
add_executable(pipelang-openapi main.cpp Export.cpp Schemas.cpp Documentation.cpp Examples.cpp
    "${support}/files.cpp" "${support}/json.cpp" "${support}/sha256.cpp"
    "${support}/../sdk-tools/DocumentationOutput.cpp")
target_include_directories(pipelang-openapi PRIVATE "${support}" "${support}/../sdk-tools")
target_link_libraries(pipelang-openapi PRIVATE pipelang_toolchain_sha256)
target_compile_features(pipelang-openapi PRIVATE cxx_std_20)
target_compile_definitions(pipelang-openapi PRIVATE "PIPELANG_OPENAPI_VERSION=\"${PROJECT_VERSION}\"")
set_target_properties(pipelang-openapi PROPERTIES CXX_EXTENSIONS OFF)
if(WIN32)
    target_sources(pipelang-openapi PRIVATE "${support}/files_windows.cpp")
    target_compile_definitions(pipelang-openapi PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00 NOMINMAX)
    target_link_libraries(pipelang-openapi PRIVATE advapi32)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(pipelang-openapi PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

include(GNUInstallDirs)
install(TARGETS pipelang-openapi RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES ../../LICENSE ../../src/native/third_party/nlohmann/LICENSE.MIT
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-openapi/licenses")
install(FILES ../../src/native/third_party/tf-psa-crypto/LICENSE
    DESTINATION "${CMAKE_INSTALL_DATADIR}/pipelang-openapi/licenses" RENAME TF-PSA-Crypto.txt)

pipelang_native_finalize("${CMAKE_CURRENT_SOURCE_DIR}")
