#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# shellcheck disable=SC2154 # Caller supplies the contained build paths.
# Shared by the contained handoff and the disconnected package test peer.
stage_openssl_transfer() {
    provider_unit stage-openssl /bin/bash "$assets/scripts/build-binding.sh" "$sdk" "$proof" "$target" openssl \
        "$PIPELANG_TLS_OPENSSL_ROOT" "$PIPELANG_TLS_OPENSSL_SSL_SHA256" "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" \
        "${PIPELANG_TLS_OPENSSL_HEADERS_SHA256:-}"

    if [[ "$target" != linux-arm64 ]]; then
        provider_unit stage-transfer /usr/bin/env \
            PIPELANG_TRANSFER_CXX="${PIPELANG_TRANSFER_CXX:-/usr/bin/c++}" \
            PIPELANG_TRANSFER_AR="${PIPELANG_TRANSFER_AR:-/usr/bin/ar}" \
            PIPELANG_TLS_SDK_PREFIX="$sdk" PIPELANG_TLS_STREAM_PROOF="$proof" \
            PIPELANG_TLS_OPENSSL_ROOT="$proof/tls-build" \
            PIPELANG_TLS_OPENSSL_CRYPTO_SHA256="$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" \
            /bin/bash "$assets/scripts/stage-transfer.sh"
    fi
}
