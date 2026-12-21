#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# shellcheck disable=SC2154 # Caller supplies the contained build paths.
# Shared by contained handoff and SDK installation. The caller owns unit execution.
stage_openssl_transfer() {
    unit configure /usr/bin/cmake -S "$PWD/modules/tls/openssl" -B "$proof/tls-build" \
        "-DCMAKE_PREFIX_PATH=$sdk" "-DCMAKE_INSTALL_PREFIX=$proof/tls-sdk" \
        "-DOPENSSL_ROOT_DIR=$PIPELANG_TLS_OPENSSL_ROOT" -DPIPELANG_TLS_WITH_NATIVE_BINDING=ON -DPIPELANG_TLS_WITH_BYTE_STREAMS=ON \
        "-DPIPELANG_TLS_OPENSSL_SSL_SHA256=$PIPELANG_TLS_OPENSSL_SSL_SHA256" \
        "-DPIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
    unit build /usr/bin/cmake --build "$proof/tls-build" --parallel 1
    unit install /usr/bin/cmake --install "$proof/tls-build"
    unit stage-tls /usr/bin/cp "$proof/tls-sdk/lib/libpipelang_tls.a" "$proof/tls-sdk/lib/libpipelang_tls_native.a" \
        "$proof/tls-sdk/lib/libpipelang_tls_byte_streams.a" "$proof/provider/"
    unit stage-shared-stream /usr/bin/cp "$sdk/share/pipelang-model/native/byte-streams/libpipelang_byte_streams.a" "$proof/provider/"
    unit stage-openssl /usr/bin/cp "$PIPELANG_TLS_OPENSSL_ROOT/lib/libssl.a" "$PIPELANG_TLS_OPENSSL_ROOT/lib/libcrypto.a" "$proof/provider/"
    test "$(digest "$proof/provider/libssl.a")" == "$PIPELANG_TLS_OPENSSL_SSL_SHA256"
    test "$(digest "$proof/provider/libcrypto.a")" == "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"

    jq -n \
        --arg target "$target" --arg native "$(digest "$proof/provider/libpipelang_tls_native.a")" \
        --arg tls "$(digest "$proof/provider/libpipelang_tls.a")" \
        --arg streams "$(digest "$proof/provider/libpipelang_tls_byte_streams.a")" \
        --arg shared "$(digest "$proof/provider/libpipelang_byte_streams.a")" \
        --arg ssl "$PIPELANG_TLS_OPENSSL_SSL_SHA256" --arg crypto "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" '{
            abi: "pipelang.native-dependency.v1",
            target: $target,
            nonblocking_operations: ["tls_abort"],
            archives: [
                {path: "libpipelang_tls_native.a", sha256: $native,
                    operations: ["tls_prepare_server", "tls_connect", "tls_accept", "tls_read", "tls_write", "tls_close", "tls_abort", "tls_digest"]},
                {path: "libpipelang_tls.a", sha256: $tls, operations: []},
                {path: "libpipelang_tls_byte_streams.a", sha256: $streams, operations: []},
                {path: "libpipelang_byte_streams.a", sha256: $shared, operations: []},
                {path: "libssl.a", sha256: $ssl, operations: []},
                {path: "libcrypto.a", sha256: $crypto, operations: []}
            ]
        }' > "$proof/openssl-native.json"
    if [[ "$target" == linux-x64 ]]; then
        unit stage-transfer /usr/bin/env \
            PIPELANG_TLS_SDK_PREFIX="$sdk" PIPELANG_TLS_STREAM_PROOF="$proof" \
            PIPELANG_TLS_OPENSSL_ROOT="$PIPELANG_TLS_OPENSSL_ROOT" \
            PIPELANG_TLS_OPENSSL_CRYPTO_SHA256="$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" \
            /bin/bash "$assets/scripts/stage-transfer.sh"
    fi
}
