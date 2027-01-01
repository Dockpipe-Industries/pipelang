# SPDX-License-Identifier: Apache-2.0
include_guard(GLOBAL)

function(_pipelang_check_dependency_consumer)
    # The build host and the dependency toolchain are checked separately
    # in VerifyInputs. Neither identifies the importing CMake target.
    set(requirement "Native dependency consumer must target Linux x86-64 GNU")
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT processor MATCHES "^(x86_64|amd64)$")
        message(FATAL_ERROR "${requirement}, got ${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if(DEFINED CMAKE_SIZEOF_VOID_P AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "${requirement}, got pointer size ${CMAKE_SIZEOF_VOID_P}")
    endif()
    foreach(language IN ITEMS C CXX)
        set(byte_order "${CMAKE_${language}_BYTE_ORDER}")
        if(NOT byte_order STREQUAL "" AND NOT byte_order STREQUAL "LITTLE_ENDIAN")
            message(FATAL_ERROR "${requirement}, got ${language} byte order ${byte_order}")
        endif()
        set(triple "${CMAKE_${language}_COMPILER_TARGET}")
        if(NOT triple STREQUAL "" AND NOT triple MATCHES "^x86_64-([a-zA-Z0-9_]+-)?linux-gnu$")
            message(FATAL_ERROR "${requirement}, got ${language} compiler target ${triple}")
        endif()
    endforeach()
endfunction()

function(_pipelang_resolver_digest language output)
    set(identity "")
    foreach(module IN ITEMS NativeDependency VerifyInputs VerifyArtifact RunDependency "${language}")
        file(SHA256 "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${module}.cmake" digest)
        string(APPEND identity "${module}=${digest}\n")
    endforeach()
    string(SHA256 digest "${identity}")
    set(${output} "${digest}" PARENT_SCOPE)
endfunction()

function(_pipelang_dependency_request contents_out digest_out)
    set(contents "# Generated native dependency request.\n")
    foreach(argument IN ITEMS
            LANGUAGE SOURCE_DIRECTORY MANIFEST MANIFEST_SHA256 LOCK_FILE LOCK_SHA256
            TOOLCHAIN_FILE TOOLCHAIN_SHA256 LIBRARY_NAME PACKAGE CACHE_DIRECTORY ARTIFACT
            RESTORE_ASSETS RESTORE_ASSETS_SHA256 CMAKE_TOOLCHAIN CMAKE_TOOLCHAIN_SHA256
            BUILD_TARGET RUSTFLAGS FEATURES SYSTEM_LIBRARIES DEFAULT_FEATURES)
        set(value "${dependency_${argument}}")
        if(value MATCHES "]====]" OR value MATCHES "[\r\n]")
            message(FATAL_ERROR "Invalid native dependency argument ${argument}")
        endif()
        string(APPEND contents "set(${argument} [====[${value}]====])\n")
    endforeach()

    # The pinned toolchain manifest includes the dependency target triple.
    # Also distinguish the consuming toolchain and the resolver implementation.
    set(identity "pipelang-native-dependency-v1\n")
    foreach(field IN ITEMS
            SYSTEM_NAME SYSTEM_VERSION SYSTEM_PROCESSOR SIZEOF_VOID_P SYSROOT
            C_COMPILER CXX_COMPILER SYSROOT_COMPILE SYSROOT_LINK
            C_COMPILER_TARGET CXX_COMPILER_TARGET C_BYTE_ORDER CXX_BYTE_ORDER
            C_COMPILER_ID CXX_COMPILER_ID C_COMPILER_VERSION CXX_COMPILER_VERSION
            C_FLAGS CXX_FLAGS LIBRARY_ARCHITECTURE)
        string(SHA256 digest "${CMAKE_${field}}")
        string(APPEND identity "${field}=${digest}\n")
    endforeach()
    _pipelang_resolver_digest("${dependency_LANGUAGE}" resolver_digest)
    string(APPEND contents "set(RESOLVER_SHA256 ${resolver_digest})\n")
    string(SHA256 request_digest "${identity}${contents}")
    set(${contents_out} "${contents}" PARENT_SCOPE)
    set(${digest_out} "${request_digest}" PARENT_SCOPE)
endfunction()

function(pipelang_add_native_dependency name)
    cmake_parse_arguments(PARSE_ARGV 1 dependency "DEFAULT_FEATURES;TESTS"
        "LANGUAGE;SOURCE_DIRECTORY;MANIFEST;MANIFEST_SHA256;LOCK_FILE;LOCK_SHA256;TOOLCHAIN_FILE;TOOLCHAIN_SHA256;LIBRARY_NAME;PACKAGE;CACHE_DIRECTORY;ARTIFACT;RESTORE_ASSETS;RESTORE_ASSETS_SHA256;CMAKE_TOOLCHAIN;CMAKE_TOOLCHAIN_SHA256;BUILD_TARGET;RUSTFLAGS"
        "FEATURES;SYSTEM_LIBRARIES")
    if(dependency_UNPARSED_ARGUMENTS OR dependency_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Unexpected or incomplete native dependency arguments")
    endif()
    if(NOT name MATCHES "^[A-Za-z][A-Za-z0-9_]*$" OR TARGET "${name}")
        message(FATAL_ERROR "Native dependency requires a unique simple target name")
    endif()
    if(NOT dependency_LANGUAGE MATCHES "^(Rust|Go|CSharp|CMake)$")
        message(FATAL_ERROR "Unsupported native dependency language; select Rust, Go, CSharp or CMake explicitly")
    endif()
    foreach(argument SOURCE_DIRECTORY MANIFEST MANIFEST_SHA256 LOCK_FILE LOCK_SHA256 TOOLCHAIN_FILE TOOLCHAIN_SHA256 LIBRARY_NAME)
        if(NOT dependency_${argument})
            message(FATAL_ERROR "Native dependency requires ${argument}")
        endif()
    endforeach()
    if(NOT dependency_LIBRARY_NAME MATCHES "^[A-Za-z][A-Za-z0-9_]*$")
        message(FATAL_ERROR "Invalid native library name")
    endif()
    if(dependency_TESTS AND NOT dependency_LANGUAGE STREQUAL "Rust")
        message(FATAL_ERROR "TESTS currently supports Rust unit tests; other profiles use linked ABI fixtures")
    endif()
    _pipelang_check_dependency_consumer()
    _pipelang_dependency_request(contents request_digest)
    set(root "${CMAKE_CURRENT_BINARY_DIR}/native-dependencies/${name}")
    set(directory "${root}/${request_digest}")
    file(MAKE_DIRECTORY "${directory}")
    set(request "${directory}/request.cmake")
    file(WRITE "${request}" "${contents}")
    file(APPEND "${request}" "set(REQUEST_SHA256 ${request_digest})\n")
    file(APPEND "${request}" "set(BUILD_RECEIPT [====[${root}/build-receipt.json]====])\n")
    file(APPEND "${request}" "set(BUILD_DIRECTORY [====[${directory}]====])\n")
    include("${request}")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/VerifyInputs.cmake")
    pipelang_verify_native_inputs()
    if(LANGUAGE STREQUAL "Rust")
        set(artifact "${directory}/cargo/${target_triple}/release/lib${LIBRARY_NAME}.a")
    elseif(LANGUAGE STREQUAL "Go")
        set(artifact "${directory}/lib${LIBRARY_NAME}.a")
    elseif(LANGUAGE STREQUAL "CSharp")
        set(artifact "${directory}/publish/${LIBRARY_NAME}.so")
    else()
        if(NOT ARTIFACT OR IS_ABSOLUTE "${ARTIFACT}" OR ARTIFACT MATCHES "(^|/)\.\.(/|$)")
            message(FATAL_ERROR "CMake requires a relative ARTIFACT within its build directory")
        endif()
        set(artifact "${directory}/cmake/${ARTIFACT}")
    endif()
    file(APPEND "${request}" "set(RESOLVED_ARTIFACT [====[${artifact}]====])\n")
    file(SHA256 "${request}" request_file_digest)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/VerifyArtifact.cmake"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RunDependency.cmake"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${LANGUAGE}.cmake")
    add_custom_target("${name}_build"
        COMMAND "${CMAKE_COMMAND}" "-DREQUEST=${request}"
            "-DREQUEST_FILE_SHA256=${request_file_digest}" -DACTION=build
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RunDependency.cmake"
        BYPRODUCTS "${artifact}" "${BUILD_RECEIPT}"
        VERBATIM COMMENT "Resolve ${LANGUAGE} native dependency ${name}")
    if(LANGUAGE STREQUAL "CSharp")
        add_library("${name}" SHARED IMPORTED GLOBAL)
    else()
        add_library("${name}" STATIC IMPORTED GLOBAL)
    endif()
    set_target_properties("${name}" PROPERTIES IMPORTED_LOCATION "${artifact}"
        INTERFACE_LINK_LIBRARIES "${SYSTEM_LIBRARIES}")
    add_dependencies("${name}" "${name}_build")
    if(dependency_TESTS)
        add_custom_target("${name}_test"
            COMMAND "${CMAKE_COMMAND}" "-DREQUEST=${request}"
                "-DREQUEST_FILE_SHA256=${request_file_digest}" -DACTION=test
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RunDependency.cmake"
            VERBATIM)
    endif()
    set("${name}_ARTIFACT" "${artifact}" PARENT_SCOPE)
endfunction()
