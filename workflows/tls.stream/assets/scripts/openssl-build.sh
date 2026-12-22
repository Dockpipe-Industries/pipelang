#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# shellcheck disable=SC2154 # Caller supplies the contained build paths.
build_static_openssl() (
    printf '%s  %s\n' 809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03 "$archive" \
        | sha256sum --check --status
    source workflows/tls.stream/assets/scripts/openssl-headers.sh
    unit extract /usr/bin/tar -xf "$archive" --strip-components=1 -C "$proof/source"
    cd "$proof/source" || exit 1
    unit configure /usr/bin/env CC=/usr/bin/gcc /usr/bin/perl ./Configure "$configuration" \
        no-shared no-pinshared no-dso no-sock no-quic no-engine no-tests \
        "--prefix=$proof/install" --libdir=lib
    unit build /usr/bin/make -j1 build_libs
    unit install /usr/bin/make -j1 install_dev
    openssl_headers "$proof/install/include" > "$proof/openssl-headers.sha256"
    sha256sum "$proof/install/lib/libssl.a" "$proof/install/lib/libcrypto.a" > "$proof/provider.sha256"
)
