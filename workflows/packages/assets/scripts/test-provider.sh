#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# shellcheck disable=SC2034,SC1091 # The sourced provider functions consume the build context.
set -euo pipefail
source workflows/packages/assets/scripts/independent-target.sh
select_independent_target "$(uname -sm)" "${PIPELANG_INDEPENDENT_ARCH:-$(uname -m)}"

# The loopback peer alone needs a server TLS provider. Keep generated inputs
# in its private staging directory and never fetch anything here.
sdk=$1
proof=$2
assets="$PWD/workflows/tls.stream/assets"
archive="$proof/openssl.tar.gz"
mkdir "$proof/source" "$proof/provider"
cp -- "$3" "$archive"

unit() {
    local name=$1
    shift
    printf 'Package provider: %s\n' "$name"
    "$@"
}

digest() {
    sha256sum < "$1" | cut -d' ' -f1
}

# Already isolated in the disconnected SDK test container.
provider_unit() {
    unit "$@"
}

source "$assets/scripts/openssl-build.sh"
source "$assets/scripts/openssl-transfer.sh"
build_static_openssl
PIPELANG_TLS_OPENSSL_ROOT="$proof/install"
PIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$(digest "$proof/install/lib/libcrypto.a")
PIPELANG_TLS_OPENSSL_SSL_SHA256=$(digest "$proof/install/lib/libssl.a")
PIPELANG_TLS_OPENSSL_HEADERS_SHA256=$(digest "$proof/openssl-headers.sha256")
stage_openssl_transfer
