set(provider "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/tf-psa-crypto")
set(pins "${provider}/SHA256SUMS")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${pins}")
file(SHA256 "${pins}" source_list_hash)
if(NOT source_list_hash STREQUAL "dfd6aa842d005972b72c1eec38bdd290c4720dc7558e260aa64e45555d1cd5bf")
    message(FATAL_ERROR "Pinned TF-PSA-Crypto source list checksum mismatch")
endif()
file(STRINGS "${pins}" provider_files)
foreach(entry IN LISTS provider_files)
    if(NOT entry MATCHES "^([0-9a-f]+)  ([a-zA-Z0-9_./-]+)$")
        message(FATAL_ERROR "Invalid TF-PSA-Crypto source pin: ${entry}")
    endif()
    set(expected "${CMAKE_MATCH_1}")
    set(source "${provider}/${CMAKE_MATCH_2}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(SHA256 "${source}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Pinned TF-PSA-Crypto source checksum mismatch: ${source}")
    endif()
endforeach()

add_library(pipelang_toolchain_sha256 STATIC
    sha256_digest.cpp
    "${provider}/drivers/builtin/src/sha256.c"
    "${provider}/platform/platform_util.c")
target_compile_features(pipelang_toolchain_sha256 PRIVATE c_std_99 cxx_std_17)
set_target_properties(pipelang_toolchain_sha256 PROPERTIES C_EXTENSIONS ON CXX_EXTENSIONS OFF)
target_compile_definitions(pipelang_toolchain_sha256 PRIVATE
    TF_PSA_CRYPTO_CONFIG_FILE="sha256_provider_config.h")
target_include_directories(pipelang_toolchain_sha256
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${provider}/core" "${provider}/include" "${provider}/drivers/builtin/include")
