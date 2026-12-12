#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

digest() {
    sha256sum "$1" | cut -d ' ' -f 1
}

export PIPELANG_TLS_SDK_PREFIX="${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?}/sdk"
export PIPELANG_TLS_NATIVE_RUNNER="$PIPELANG_TLS_SDK_PREFIX/bin/pipelang-contained"
export PIPELANG_TLS_PROVIDER_PROOF="${RUNNER_TEMP:?}/pipelang-openssl"
export PIPELANG_TLS_OPENSSL_ARCHIVE="$RUNNER_TEMP/openssl-3.5.10.tar.gz"
export PIPELANG_TLS_STREAM_PROOF="$RUNNER_TEMP/pipelang-tls-handoff"
export PIPELANG_TLS_OPENSSL_ROOT="$PIPELANG_TLS_PROVIDER_PROOF/install"
PIPELANG_TLS_RUNNER_SHA256=$(digest "$PIPELANG_TLS_NATIVE_RUNNER")
PIPELANG_TLS_SDK_SHA256=$(digest "$PIPELANG_TLS_SDK_PREFIX/share/pipelang-model/sdk-manifest.json")
PIPELANG_TLS_LLC=$(command -v llc)
export PIPELANG_TLS_RUNNER_SHA256 PIPELANG_TLS_SDK_SHA256 PIPELANG_TLS_LLC

scripts="$PWD/workflows/tls.stream/assets/scripts"
curl --fail --silent --show-error --location --retry 3 --max-time 90 \
    https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz \
    --output "$PIPELANG_TLS_OPENSSL_ARCHIVE"
bash "$scripts/static-provider.sh"
PIPELANG_TLS_OPENSSL_SSL_SHA256=$(digest "$PIPELANG_TLS_OPENSSL_ROOT/lib/libssl.a")
PIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$(digest "$PIPELANG_TLS_OPENSSL_ROOT/lib/libcrypto.a")
export PIPELANG_TLS_OPENSSL_SSL_SHA256 PIPELANG_TLS_OPENSSL_CRYPTO_SHA256

bash "$scripts/handoff.sh"
printf 'Native execution on %s, SDK manifest %s\n' "$(uname -sm)" "$PIPELANG_TLS_SDK_SHA256"
sha256sum "$PIPELANG_TLS_OPENSSL_ARCHIVE" "$PIPELANG_TLS_STREAM_PROOF"/provider/{native.json,*.a} \
    "$PIPELANG_TLS_STREAM_PROOF"/{async-peers,peers,installed-binding/app} "$scripts/../handoff/AsyncEntry.pipe"
