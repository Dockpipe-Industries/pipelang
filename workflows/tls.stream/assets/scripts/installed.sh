#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

if [[ $(uname -s) != Linux ]]; then
    exec /bin/bash workflows/tls.stream/assets/scripts/installed-portable.sh
fi

digest() {
    sha256sum < "$1" | cut -d' ' -f1
}

export PIPELANG_TLS_SDK_PREFIX="${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?}/sdk"
export PIPELANG_TLS_NATIVE_RUNNER="$PIPELANG_TLS_SDK_PREFIX/bin/pipelang-contained"
PIPELANG_TLS_RUNNER_SHA256=$(digest "$PIPELANG_TLS_NATIVE_RUNNER")
PIPELANG_TLS_SDK_SHA256=$(digest "$PIPELANG_TLS_SDK_PREFIX/share/pipelang-model/sdk-manifest.json")
PIPELANG_TLS_LLC=$(command -v llc)
export PIPELANG_TLS_RUNNER_SHA256 PIPELANG_TLS_SDK_SHA256 PIPELANG_TLS_LLC

scripts="$PWD/workflows/tls.stream/assets/scripts"
: "${RUNNER_TEMP:?Select an empty work directory}"
case "${PIPELANG_TLS_PROVIDER:-openssl}" in
    openssl)
        export PIPELANG_TLS_PROVIDER_PROOF="$RUNNER_TEMP/pipelang-openssl"
        export PIPELANG_TLS_OPENSSL_ARCHIVE="$RUNNER_TEMP/openssl-3.5.10.tar.gz"
        export PIPELANG_TLS_STREAM_PROOF="$RUNNER_TEMP/pipelang-tls-handoff"
        curl --fail --silent --show-error --location --retry 3 --max-time 90 \
            https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz \
            --output "$PIPELANG_TLS_OPENSSL_ARCHIVE"
        bash "$scripts/static-provider.sh"
        prefix="$PIPELANG_TLS_PROVIDER_PROOF/install"
        PIPELANG_TLS_OPENSSL_SSL_SHA256=$(digest "$prefix/lib/libssl.a")
        PIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$(digest "$prefix/lib/libcrypto.a")
        PIPELANG_TLS_OPENSSL_HEADERS_SHA256=$(digest "$PIPELANG_TLS_PROVIDER_PROOF/openssl-headers.sha256")
        export PIPELANG_TLS_OPENSSL_SSL_SHA256 PIPELANG_TLS_OPENSSL_CRYPTO_SHA256 PIPELANG_TLS_OPENSSL_HEADERS_SHA256
        export PIPELANG_TLS_OPENSSL_ROOT="$RUNNER_TEMP/relocated-openssl"
        cp -R "$prefix" "$PIPELANG_TLS_OPENSSL_ROOT"
        ;;
    rustls)
        export PIPELANG_TLS_PROVIDER_PROOF="$RUNNER_TEMP/pipelang-rustls"
        export PIPELANG_TLS_STREAM_PROOF="$RUNNER_TEMP/pipelang-rustls-handoff"
        bash "$scripts/rustls-fixture.sh"
        PIPELANG_TLS_RUSTLS_LINKER=$(command -v ld.lld)
        PIPELANG_TLS_RUSTLS_LINKER_SHA256=$(digest "$PIPELANG_TLS_RUSTLS_LINKER")
        PIPELANG_TLS_RUSTLS_SUMS_SHA256=$(digest "$PIPELANG_TLS_PROVIDER_PROOF/rustls/SHA256SUMS")
        PIPELANG_TLS_CRYPTO_SUMS_SHA256=$(digest "$PIPELANG_TLS_PROVIDER_PROOF/crypto/SHA256SUMS")
        export PIPELANG_TLS_RUSTLS_LINKER PIPELANG_TLS_RUSTLS_LINKER_SHA256
        export PIPELANG_TLS_RUSTLS_SUMS_SHA256 PIPELANG_TLS_CRYPTO_SUMS_SHA256
        export PIPELANG_TLS_RUSTLS_PREFIX="$RUNNER_TEMP/relocated-rustls"
        export PIPELANG_TLS_CRYPTO_PREFIX="$RUNNER_TEMP/relocated-crypto"
        mv "$PIPELANG_TLS_PROVIDER_PROOF/rustls" "$PIPELANG_TLS_RUSTLS_PREFIX"
        mv "$PIPELANG_TLS_PROVIDER_PROOF/crypto" "$PIPELANG_TLS_CRYPTO_PREFIX"
        ;;
    *) exit 2 ;;
esac

export PIPELANG_TLS_CATALOG_FIXTURE_CLI="${DOCKPIPE_BIN:?}"
bash "$scripts/handoff.sh"
proof=$PIPELANG_TLS_STREAM_PROOF
grep '^Catalog .* passed$' "$proof/units/catalog-fixture.output"
cat "$proof/units/binding-refusals.output"
for audit in "$proof"/units/stage-*.audit.json; do
    jq -c '{trace_sha256, status, executables}' "$audit"
done
printf 'Native execution on %s, SDK manifest %s\n' "$(uname -sm)" "$PIPELANG_TLS_SDK_SHA256"
sha256sum "$proof"/provider/{native.json,*.a} "$proof"/{async-peers,peers,catalog-peer} "$scripts/../handoff/AsyncEntry.pipe"
if [[ ${PIPELANG_TLS_PROVIDER:-openssl} == openssl ]]; then
    sha256sum "$PIPELANG_TLS_OPENSSL_ARCHIVE" "$proof/installed-binding/app" "$proof/openssl-native.json"
else
    sha256sum "$proof/tls-sdk/lib/pipelang/tls-rustls/native.json"
fi
