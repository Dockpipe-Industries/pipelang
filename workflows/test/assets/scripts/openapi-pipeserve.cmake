# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# The reviewed PipeServe transport uses Linux accept4 and socket-enabled OpenSSL.
set(revision 2cd0de087bd585ad0cdd62b09f3cb4f0c0ecdd06)
set(archive "${root}/pipeserve.tar.gz")
file(DOWNLOAD "https://codeload.github.com/Dockpipe-Industries/pipeserve/tar.gz/${revision}"
    "${archive}" TIMEOUT 90 TLS_VERIFY ON
    EXPECTED_HASH SHA256=ba1ea0ee6099222c63105c841ef22571c8aea19fd98d5eecd9c86691b517fa4c)
file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${root}/source")
execute_process(COMMAND "${HOST_CXX}" -print-multiarch OUTPUT_VARIABLE architecture
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT architecture MATCHES "^(x86_64|aarch64)-linux-gnu$")
    message(FATAL_ERROR "Expected a native Linux toolchain")
endif()
set(provider "${sysroot}/lib/${architecture}")
set(prefix "${root}/install")
run("${CMAKE_COMMAND}" -S "${root}/source/pipeserve-${revision}" -B "${root}/pipeserve"
    "-DCMAKE_CXX_COMPILER=${HOST_CXX}" "-DCMAKE_PREFIX_PATH=${SDK}" "-DCMAKE_INSTALL_PREFIX=${prefix}"
    -DPIPE_SERVE_TLS_BACKEND=OpenSSL -DPIPE_SERVE_BUILD_TESTS=OFF
    -DPIPE_SERVE_OPENSSL_INCLUDE=${sysroot}/include "-DPIPE_SERVE_OPENSSL_ARCH_INCLUDE=${sysroot}/include/${architecture}"
    "-DPIPE_SERVE_OPENSSL_SSL_LIBRARY=${provider}/libssl.a" "-DPIPE_SERVE_OPENSSL_CRYPTO_LIBRARY=${provider}/libcrypto.a")
run("${CMAKE_COMMAND}" --build "${root}/pipeserve" --parallel 1)
run("${CMAKE_COMMAND}" --install "${root}/pipeserve")
run("${CMAKE_COMMAND}" -S "${consumer}" -B "${root}/live" "-DCMAKE_CXX_COMPILER=${HOST_CXX}"
    "-DCMAKE_CXX_FLAGS=--param ggc-min-expand=5 --param ggc-min-heapsize=16384"
    "-DCMAKE_PREFIX_PATH=${SDK}" "-DPipeServe_DIR=${prefix}/lib/cmake/PipeServe" -DOPENAPI_WITH_PIPESERVE=ON
    "-DOPENAPI_JSON_INCLUDE_DIRECTORY=${SOURCE}/src/native/third_party/nlohmann")
run("${CMAKE_COMMAND}" --build "${root}/live" --parallel 1)
set(ENV{TMPDIR} "${root}")
run("${node}" "${SOURCE}/tests/openapi/live.mjs" "${root}/live/widget-server"
    "${PROOF}/openapi.json" "${modules}/ajv/dist/2020.js")
