cmake_minimum_required(VERSION 3.21.1)
project(PipeLangJsonContracts LANGUAGES CXX)

find_package(PipeLangModel 0.1.0 EXACT CONFIG REQUIRED)
set(PIPELANG_JSON_LIBRARY_ROOT "${PipeLangModel_SOURCE_LIBRARY_DIRECTORY}/json"
    CACHE PATH "Immutable PipeLang.Json source library")
set(PIPELANG_TESTING_LIBRARY_ROOT "${PipeLangModel_SOURCE_LIBRARY_DIRECTORY}/testing"
    CACHE PATH "Immutable PipeLang.Testing source library")
set(references "")
foreach(library_root IN ITEMS "${PIPELANG_JSON_LIBRARY_ROOT}" "${PIPELANG_TESTING_LIBRARY_ROOT}")
    file(REAL_PATH "${library_root}" library_root)
    file(SHA256 "${library_root}/library.json" library_sha256)
    string(REPLACE "\\" "\\\\" library_json "${library_root}")
    string(REPLACE "\"" "\\\"" library_json "${library_json}")
    string(REPLACE "\n" "\\n" library_json "${library_json}")
    string(REPLACE "\r" "\\r" library_json "${library_json}")
    string(REPLACE "\t" "\\t" library_json "${library_json}")
    if(NOT references STREQUAL "")
        string(APPEND references ",")
    endif()
    string(APPEND references "{\"root\":\"${library_json}\",\"descriptor\":\"library.json\",\"sha256\":\"${library_sha256}\"}")
endforeach()
set(source_references "${CMAKE_CURRENT_BINARY_DIR}/json-libraries.json")
file(WRITE "${source_references}"
    "{\"protocol\":\"pipelang.source-library-references.v1\",\"libraries\":[${references}]}\n")

# Pair generated partitions only. Preserve explicit unity policies and
# compile the reader and native test drivers independently.
set(json_batch_options)
if(NOT DEFINED CMAKE_UNITY_BUILD AND NOT DEFINED CMAKE_UNITY_BUILD_BATCH_SIZE)
    if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$"
            AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        list(APPEND json_batch_options BATCH_IMPLEMENTATIONS)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"
            AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        list(APPEND json_batch_options BATCH_IMPLEMENTATIONS)
    endif()
endif()

pipelang_add_model(json_model
    PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}"
    ENTRY Entry.pipe
    NAMESPACE pipelang_json_tests
    SOURCE_LIBRARIES "${source_references}"
    RESOURCE_BUDGET "${CMAKE_CURRENT_SOURCE_DIR}/compiler-budget.json"
    COMPILATION COMPILED
    ${json_batch_options}
    OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")

# Each generated implementation includes the same object declarations. Keep
# the precompiled header private to its build and instrumentation settings.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"
        AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    get_target_property(model_implementation json_model PIPELANG_IMPLEMENTATION_TARGET)
    target_precompile_headers("${model_implementation}" PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/Objects.hpp")
endif()

option(PIPELANG_JSON_SANITIZERS "Instrument JSON reader and generated source contracts" OFF)
set(json_reader PipeLang::JsonReader)
if(PIPELANG_JSON_SANITIZERS)
    set(fixture_sanitizers address,undefined)
    if(WIN32 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(fixture_sanitizers undefined)
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "JSON ASan/UBSan requires a compatible GNU or Clang compiler")
    endif()
    if(NOT DEFINED PipeLangModel_JSON_READER_SOURCE_DIRECTORY)
        message(FATAL_ERROR "Selected SDK does not provide immutable native JSON reader sources")
    endif()
    set(sanitizer_debug -g)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # Keep function and line information for sanitizer stacks. Full local
        # variable debug records increased time and memory in generated C++.
        set(sanitizer_debug -g1)
    endif()
    set(sanitizer_compile_options
        -O1 "${sanitizer_debug}" -fsanitize=${fixture_sanitizers} -fno-omit-frame-pointer)

    set(json_sources "${PipeLangModel_JSON_READER_SOURCE_DIRECTORY}")
    file(SHA256 "${json_sources}/third_party/nlohmann/json.hpp" json_header_sha256)
    if(NOT json_header_sha256 STREQUAL "aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63")
        message(FATAL_ERROR "Installed pinned JSON header checksum mismatch")
    endif()

    add_library(json_instrumented_reader STATIC "${json_sources}/Reader.cpp"
        "${json_sources}/DocumentWriter.cpp")
    get_target_property(json_includes PipeLang::JsonReader INTERFACE_INCLUDE_DIRECTORIES)
    target_include_directories(json_instrumented_reader PUBLIC "${json_includes}"
        PRIVATE "${json_sources}/third_party")
    target_compile_features(json_instrumented_reader PUBLIC cxx_std_20)
    set_target_properties(json_instrumented_reader PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_options(json_instrumented_reader PRIVATE ${sanitizer_compile_options})
    target_link_options(json_instrumented_reader INTERFACE -fsanitize=${fixture_sanitizers})
    _pipelang_model_resolve_cxx_resource_profile(resource_profile resource_response resource_digest resource_dependency)
    _pipelang_model_apply_cxx_resource_profile(json_instrumented_reader
        "${resource_profile}" "${resource_response}" "${resource_digest}")
    if(resource_response)
        target_compile_options(json_instrumented_reader PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:@${resource_response}>")
    endif()
    set(json_reader json_instrumented_reader)

    target_compile_options(json_model INTERFACE ${sanitizer_compile_options})
    target_link_options(json_model INTERFACE -fsanitize=${fixture_sanitizers})

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64"
            AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # Avoid spending the sanitizer build budget inlining generated code.
        # Keep the reader, test drivers and normal model at their original settings.
        target_compile_options("${model_implementation}" PRIVATE -Og)
    endif()
endif()

add_executable(json_contracts Main.cpp)
add_executable(json_wire_source_contracts WireInputSourceContracts.cpp)
target_link_libraries(json_wire_source_contracts PRIVATE json_model "${json_reader}")
add_executable(json_document_writer_source_contracts DocumentWriterSourceContracts.cpp)
target_link_libraries(json_document_writer_source_contracts PRIVATE json_model "${json_reader}")
add_executable(json_typed_codec_contracts TypedCodecContracts.cpp)
target_link_libraries(json_typed_codec_contracts PRIVATE json_model "${json_reader}")
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/net-201-control.json" net201_fixture_sha256)
if(NOT net201_fixture_sha256 STREQUAL "71dd91feeeb7cbd53c6c4f90df1f20ec17cad032b43c50256b466d5b8c392a3c")
    message(FATAL_ERROR "Pinned NET-201 control fixture checksum mismatch")
endif()
configure_file(fixtures/net-201-control.json net-201-control.json COPYONLY)
target_compile_definitions(json_typed_codec_contracts PRIVATE
    PIPELANG_NET201_FIXTURE="${CMAKE_CURRENT_BINARY_DIR}/net-201-control.json")
add_executable(json_value_render_source_contracts ValueRenderSourceContracts.cpp)
target_link_libraries(json_value_render_source_contracts PRIVATE json_model "${json_reader}")
target_link_libraries(json_contracts PRIVATE json_model "${json_reader}")
add_executable(json_string_index_source_contracts StringIndexSourceContracts.cpp)
target_link_libraries(json_string_index_source_contracts PRIVATE json_model "${json_reader}")
add_executable(json_string_index_contracts StringIndexContracts.cpp)
add_executable(json_native_contracts NativeContracts.cpp)
add_executable(json_wire_input_contracts WireInputContracts.cpp)
add_executable(json_document_writer_contracts DocumentWriterContracts.cpp)
add_executable(json_value_render_contracts ValueRenderContracts.cpp)
add_executable(json_maximum_input_contracts MaximalInputContracts.cpp)
foreach(target IN ITEMS json_native_contracts json_maximum_input_contracts json_string_index_contracts
        json_value_render_contracts json_document_writer_contracts json_wire_input_contracts)
    target_link_libraries(${target} PRIVATE "${json_reader}")
    if(PIPELANG_JSON_SANITIZERS)
        target_compile_options(${target} PRIVATE ${sanitizer_compile_options})
        target_link_options(${target} PRIVATE -fsanitize=${fixture_sanitizers})
    endif()
endforeach()
foreach(target IN ITEMS json_contracts json_native_contracts json_maximum_input_contracts
        json_string_index_contracts json_string_index_source_contracts json_value_render_contracts
        json_value_render_source_contracts json_document_writer_contracts json_document_writer_source_contracts
        json_wire_input_contracts json_wire_source_contracts json_typed_codec_contracts)
    target_compile_features(${target} PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endforeach()
enable_testing()

# Linux CI timings and headroom are recorded in README.md.
function(add_json_contract target normal_seconds sanitizer_seconds arm64_sanitizer_seconds)
    # Bind reuse to this configuration's registered binaries, including sanitizer mode.
    set_property(DIRECTORY APPEND PROPERTY PIPELANG_JSON_CONTRACTS "${target}")
    add_test(NAME "${target}" COMMAND "${target}" ${ARGN})
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
            AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|aarch64|arm64)$")
        if(NOT PIPELANG_JSON_SANITIZERS)
            set(seconds "${normal_seconds}")
        elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
            set(seconds "${arm64_sanitizer_seconds}")
        else()
            set(seconds "${sanitizer_seconds}")
        endif()
        set_tests_properties("${target}" PROPERTIES TIMEOUT "${seconds}")
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/test-timeouts/${target}.seconds"
            CONTENT "${seconds}\n")
    endif()
endfunction()

#                                             normal  x64 ASan  ARM64 ASan
add_json_contract(json_contracts                   3         8        120)
add_json_contract(json_typed_codec_contracts       3         3          5)
add_json_contract(json_native_contracts            3         3         25)
add_json_contract(json_maximum_input_contracts      3         8        330)
add_json_contract(json_string_index_contracts      3         3         90)
add_json_contract(json_string_index_source_contracts 3       3          8)
add_json_contract(json_value_render_contracts      3         3         40)
add_json_contract(json_value_render_source_contracts 3       3          5)
add_json_contract(json_document_writer_contracts   3         3          5)
add_json_contract(json_document_writer_source_contracts 3    3          5
    "${CMAKE_CURRENT_BINARY_DIR}/json-document-writer-source-out.json")
add_json_contract(json_wire_input_contracts        3         3          5)
add_json_contract(json_wire_source_contracts       3         3          5)

if(NOT PIPELANG_JSON_SANITIZERS)
    add_test(NAME json_large_array COMMAND json_maximum_input_contracts --large)
    set_tests_properties(json_large_array PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE
        LABELS "json;json-native-library;json-resource-boundary")
endif()

option(PIPELANG_JSON_RESOURCE_REGRESSION "Run the calibrated Linux x64 release JSON resource workloads" OFF)
if(PIPELANG_JSON_RESOURCE_REGRESSION)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$"
            OR PIPELANG_JSON_SANITIZERS OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "JSON resource regression workloads require the Linux x64 normal release profile")
    endif()
    add_executable(json_resource_regression ResourceRegression.cpp)
    target_compile_features(json_resource_regression PRIVATE cxx_std_20)
    target_link_libraries(json_resource_regression PRIVATE PipeLang::JsonReader)
    add_json_contract(json_resource_regression 3 3 5 "${CMAKE_CURRENT_BINARY_DIR}/net-201-control.json")
    set_tests_properties(json_resource_regression PROPERTIES LABELS "json;json-native-library;json-resource-boundary")
endif()

# The direct native application ABI is validated by workflows/native.debug.
# These labels describe the installed CMake consumer's own test boundaries.
set_tests_properties(
    json_native_contracts json_string_index_contracts json_value_render_contracts
    json_document_writer_contracts json_wire_input_contracts
    PROPERTIES LABELS "json;json-native-library")
set_tests_properties(json_maximum_input_contracts
    PROPERTIES LABELS "json;json-native-library;json-resource-boundary")
set_tests_properties(
    json_contracts json_string_index_source_contracts json_value_render_source_contracts
    json_wire_source_contracts
    PROPERTIES LABELS "json;json-installed-sdk;json-generated-source")
set_tests_properties(json_document_writer_source_contracts
    PROPERTIES LABELS "json;json-installed-sdk;json-generated-source;json-file-io")

get_property(contract_targets DIRECTORY PROPERTY PIPELANG_JSON_CONTRACTS)
add_custom_target(json_registered_contracts DEPENDS ${contract_targets})
list(SORT contract_targets)
string(REPLACE ";" "\n" contract_inventory "${contract_targets}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/json-contracts.txt" "${contract_inventory}\n")

# These executables reuse the normal consumer's generated codec. Keep the
# paired historical Linux baseline in its own profile project.
if(NOT PIPELANG_JSON_SANITIZERS)
    add_executable(json_profile_native EXCLUDE_FROM_ALL profile/NativeProfile.cpp)
    add_executable(json_profile_typed EXCLUDE_FROM_ALL profile/TypedProfile.cpp)
    target_link_libraries(json_profile_native PRIVATE PipeLang::JsonReader)
    target_link_libraries(json_profile_typed PRIVATE json_model PipeLang::JsonReader)
    foreach(target json_profile_native json_profile_typed)
        target_compile_features(${target} PRIVATE cxx_std_20)
        if(WIN32)
            target_link_libraries(${target} PRIVATE psapi)
        endif()
    endforeach()
    add_custom_target(json_installed_profiles DEPENDS json_profile_native json_profile_typed)
endif()
