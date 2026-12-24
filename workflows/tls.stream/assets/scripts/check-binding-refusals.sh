#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Each case invokes the real staging path in its own fresh proof. An unrelated
# compiler or process failure must never count as an admission refusal.
set -euo pipefail

source workflows/tls.stream/assets/scripts/binding-tools.sh
sdk=$1
proof=$2
target=$3
provider=$4
shift 4
inputs="$proof/negative-inputs"
mkdir "$inputs"
binding=workflows/tls.stream/assets/scripts/build-binding.sh

reject() {
    local name=$1 expected=$2 requested_target=$3
    shift 3
    local attempt="$proof/reject-$name"
    mkdir -p "$attempt/provider"
    if /bin/bash "$binding" "$sdk" "$attempt" "$requested_target" "$provider" "$@" > "$attempt/output" 2>&1; then
        echo "Unexpectedly admitted $name" >&2
        exit 1
    fi
    grep -F -- "$expected" "$attempt/output"
    test ! -e "$attempt/openssl-native.json"
    test ! -e "$attempt/tls-sdk/lib/pipelang/tls-rustls/native.json"
}

reject target 'Unexpected native TLS target' linux-other "$@"
case "$provider" in
    openssl)
        mkdir "$inputs/lib"
        cp "$1/lib/libssl.a" "$1/lib/libcrypto.a" "$inputs/lib/"
        cp -R "$1/include" "$inputs/"

        printf '\n' >> "$inputs/include/openssl/ssl.h"
        reject headers "TLS input digest mismatch: $proof/reject-headers/tls-build/headers.sha256" \
            "$target" "$inputs" "$2" "$3" "$4"

        cp "$1/include/openssl/ssl.h" "$inputs/include/openssl/ssl.h"
        printf '\n' >> "$inputs/lib/libssl.a"
        reject archive "TLS input digest mismatch: $proof/reject-archive/provider/libssl.a" \
            "$target" "$inputs" "$2" "$3" "$4"
        ;;
    rustls)
        cp -R "$1" "$inputs/rustls"
        cp -R "$3" "$inputs/crypto"
        reject inventory 'TLS input digest mismatch:' "$target" "$inputs/rustls" "$4" "$inputs/crypto" "$2"

        awk '{ sub(/\r$/, "") } substr($0, 67) != "include/rustls.h"' \
            "$1/SHA256SUMS" > "$inputs/rustls/SHA256SUMS"
        incomplete=$(sha256sum - < "$inputs/rustls/SHA256SUMS" | cut -d' ' -f1)
        reject missing 'Missing or ambiguous TLS input: include/rustls.h' "$target" \
            "$inputs/rustls" "$incomplete" "$inputs/crypto" "$4"

        cat "$1/SHA256SUMS" "$1/SHA256SUMS" > "$inputs/rustls/SHA256SUMS"
        duplicated=$(sha256sum - < "$inputs/rustls/SHA256SUMS" | cut -d' ' -f1)
        reject duplicate 'Missing or ambiguous TLS input: include/rustls.h' "$target" \
            "$inputs/rustls" "$duplicated" "$inputs/crypto" "$4"
        cp "$1/SHA256SUMS" "$inputs/rustls/SHA256SUMS"

        printf '\n' >> "$inputs/crypto/include/pipelang_crypto_stream.h"
        reject headers 'pipelang_crypto_stream.h: FAILED' "$target" "$inputs/rustls" "$2" "$inputs/crypto" "$4"
        cp "$3/include/pipelang_crypto_stream.h" "$inputs/crypto/include/pipelang_crypto_stream.h"
        printf '\n' >> "$inputs/rustls/lib/librustls_ffi.a"
        reject archive 'librustls_ffi.a: FAILED' "$target" "$inputs/rustls" "$2" "$inputs/crypto" "$4"
        ;;
    *) exit 2 ;;
esac
