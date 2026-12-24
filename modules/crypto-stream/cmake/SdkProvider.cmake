# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Reuse the exact provider source checked by src/native/support/hash.
set(crypto_root "${CMAKE_CURRENT_LIST_DIR}/..")
set(crypto_provider "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/third_party/tf-psa-crypto")
add_library(pipelang_sdk_crypto STATIC
    "${crypto_root}/native-binding/Dependency.cpp"
    "${crypto_root}/native-binding/DigestComparison.cpp"
    "${crypto_provider}/drivers/builtin/src/sha256.c"
    "${crypto_provider}/utilities/constant_time.c"
    "${crypto_provider}/platform/platform_util.c")
target_compile_features(pipelang_sdk_crypto PRIVATE c_std_99 cxx_std_20)
target_compile_definitions(pipelang_sdk_crypto PRIVATE PIPELANG_SDK_CRYPTO
    TF_PSA_CRYPTO_CONFIG_FILE="sha256_provider_config.h")
target_include_directories(pipelang_sdk_crypto PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/native/include"
    "${PIPELANG_MODEL_SOURCE_ROOT}/src/native/support/hash"
    "${crypto_provider}/core" "${crypto_provider}/include" "${crypto_provider}/drivers/builtin/include")
if(APPLE)
    target_compile_options(pipelang_sdk_crypto PRIVATE -mmacosx-version-min=11.0)
endif()

install(TARGETS pipelang_sdk_crypto ARCHIVE DESTINATION "${model_native_application_directory}")
install(DIRECTORY "${crypto_root}/standalone" "${crypto_root}/comparison"
    DESTINATION "${model_native_application_directory}/crypto")
file(SHA256 "${crypto_provider}/SHA256SUMS" crypto_provider_pin)
configure_file("${CMAKE_CURRENT_LIST_DIR}/InstallSdkProvider.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/InstallSdkProvider.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallSdkProvider.cmake")
