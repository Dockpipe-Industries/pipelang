#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# CI fixture acquisition is separate from the pinned installed-prefix path.
# shellcheck disable=SC2154
# Git Bash ships MSYS Perl with only part of the core library. Use a single
# pinned source distribution for the missing pure Perl modules. Keep the
# interpreter and all architecture-specific extensions on the native host.
fixture_perl_libraries() {
    local archive="$proof/perl.tar.gz"
    local url=https://cpan.metacpan.org/authors/id/L/LE/LEONT/perl-5.44.0.tar.gz
    local checksum=3b855066b92491cb40e86affb1ca57d1a388aa43e51b91c7806a32c2f65f96c3
    curl --disable --fail --silent --show-error --location --retry 3 --max-time 120 \
        --max-filesize 33554432 --proto '=https' --output "$archive" "$url"
    if [[ $(digest "$archive") != "$checksum" ]]; then
        echo 'Perl source distribution checksum mismatch' >&2
        exit 1
    fi

    local name
    local libraries=()
    for name in Locale-Maketext-Simple ExtUtils-MakeMaker Pod-Usage Pod-Simple \
        Pod-Escapes podlators Text-Tabs Text-ParseWords; do
        libraries+=("perl-5.44.0/cpan/$name/lib")
    done
    mkdir -p "$proof/perl/lib"
    # shellcheck disable=SC2016
    unit perl "$shell" -c 'tar -xf "$1" --strip-components=4 -C "$2" "${@:3}"' \
        perl "$archive" "$proof/perl/lib" "${libraries[@]}"
}

prepare_fixture() {
    local url archive checksum
    if [[ $provider == openssl ]]; then
        url=https://github.com/openssl/openssl/releases/download/openssl-3.5.10/openssl-3.5.10.tar.gz
        checksum=809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03
    else
        url=https://api.github.com/repos/rustls/rustls-ffi/tarball/v0.15.7
        checksum=db881d08ccfd7fde80717bc752c50b9bafb2a06ed80c7c9640d6a236aaf69819
    fi
    archive="$proof/source.tar.gz"
    curl --disable --fail --silent --show-error --location --retry 3 --max-time 120 \
        --max-filesize 67108864 --proto '=https' --output "$archive" "$url"
    if [[ $(digest "$archive") != "$checksum" ]]; then
        echo "Upstream source checksum mismatch: $provider" >&2
        exit 1
    fi
    mkdir "$proof/source"
    # The contained shell receives the verified archive paths as arguments.
    # shellcheck disable=SC2016
    unit extract "$shell" -c 'tar -xf "$1" --strip-components=1 -C "$2"' extract "$archive" "$proof/source"
    if [[ $provider == openssl && $target == windows-* ]]; then
        fixture_perl_libraries
    fi
    provider_unit prepare /bin/bash "$scripts/portable-build-inputs.sh" "$proof" "$target" "$provider"
    if [[ "$provider" == openssl ]]; then
        PIPELANG_TLS_OPENSSL_ROOT="$proof/openssl"
        PIPELANG_TLS_OPENSSL_SSL_SHA256=$(digest "$proof/openssl/lib/libssl.a")
        PIPELANG_TLS_OPENSSL_CRYPTO_SHA256=$(digest "$proof/openssl/lib/libcrypto.a")
        PIPELANG_TLS_OPENSSL_HEADERS_SHA256=$(digest "$proof/openssl-headers.sha256")
        export PIPELANG_TLS_OPENSSL_ROOT PIPELANG_TLS_OPENSSL_SSL_SHA256
        export PIPELANG_TLS_OPENSSL_CRYPTO_SHA256 PIPELANG_TLS_OPENSSL_HEADERS_SHA256
    else
        PIPELANG_TLS_RUSTLS_PREFIX="$proof/rustls"
        PIPELANG_TLS_CRYPTO_PREFIX="$proof/crypto"
        PIPELANG_TLS_RUSTLS_SUMS_SHA256=$(digest "$proof/rustls/SHA256SUMS")
        PIPELANG_TLS_CRYPTO_SUMS_SHA256=$(digest "$proof/crypto/SHA256SUMS")
        export PIPELANG_TLS_RUSTLS_PREFIX PIPELANG_TLS_CRYPTO_PREFIX
        export PIPELANG_TLS_RUSTLS_SUMS_SHA256 PIPELANG_TLS_CRYPTO_SUMS_SHA256
    fi
}
