#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

: "${PIPELANG_TLS_OPENSSL_ARCHIVE:?Select the official OpenSSL 3.5.10 release archive}"
: "${PIPELANG_TLS_NATIVE_RUNNER:?Select the qualified native containment runner}"
: "${PIPELANG_TLS_RUNNER_SHA256:?Pin the runner}"
: "${PIPELANG_TLS_PROVIDER_PROOF:?Select an absolute fresh provider proof directory}"
archive="$PIPELANG_TLS_OPENSSL_ARCHIVE"
runner="$PIPELANG_TLS_NATIVE_RUNNER"
proof="$PIPELANG_TLS_PROVIDER_PROOF"
[[ "$proof" == /* && "$proof/" != "$PWD/"* && "$archive" == /* && "$runner" == /* ]]
case "$(uname -sm)" in
    "Linux x86_64") configuration=linux-x86_64 ;;
    "Linux aarch64") configuration=linux-aarch64 ;;
    *) exit 2 ;;
esac
printf '%s  %s\n' "$PIPELANG_TLS_RUNNER_SHA256" "$runner" | sha256sum --check --status
printf '%s  %s\n' 809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03 "$archive" \
    | sha256sum --check --status

if [[ "${1:-}" != --inside ]]; then
    mkdir "$proof"
    exec "$runner" job --output "$proof/job" --estate "$proof" --timeout 720 -- \
        /usr/bin/env PIPELANG_TLS_OPENSSL_ARCHIVE="$archive" PIPELANG_TLS_NATIVE_RUNNER="$runner" \
        PIPELANG_TLS_RUNNER_SHA256="$PIPELANG_TLS_RUNNER_SHA256" PIPELANG_TLS_PROVIDER_PROOF="$proof" \
        /bin/bash "$0" --inside
fi

: "${CONTAINED_JOB_SLICE:?Native containment is required}"
mkdir "$proof/units" "$proof/source"
unit() {
    local name="$1"
    shift
    "$runner" unit --output "$proof/units/$name" --estate "$proof" --timeout 600 -- "$@"
}

unit extract /usr/bin/tar -xf "$archive" --strip-components=1 -C "$proof/source"
cd "$proof/source"
unit configure /usr/bin/env CC=/usr/bin/gcc /usr/bin/perl ./Configure "$configuration" \
    no-shared no-pinshared no-dso no-sock no-quic no-engine no-tests \
    "--prefix=$proof/install" --libdir=lib
unit build /usr/bin/make -j1 build_libs
unit install /usr/bin/make -j1 install_dev
sha256sum "$proof/install/lib/libssl.a" "$proof/install/lib/libcrypto.a" > "$proof/provider.sha256"
