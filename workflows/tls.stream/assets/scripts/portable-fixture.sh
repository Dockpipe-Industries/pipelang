#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# CI fixture acquisition is separate from the pinned installed-prefix path.
# shellcheck disable=SC2154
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
    # Git for Windows omits the pure Perl module required by IPC::Cmd.
    # Preserve the MSYS Perl path semantics without changing the host.
    if [[ $provider == openssl && $target == windows-* ]]; then
        local locale="$proof/locale.tar.gz"
        local locale_url=https://cpan.metacpan.org/authors/id/J/JE/JESSE/Locale-Maketext-Simple-0.21.tar.gz
        local locale_sha256=b009ff51f4fb108d19961a523e99b4373ccf958d37ca35bf1583215908dca9a9
        curl --disable --fail --silent --show-error --location --retry 3 --max-time 60 \
            --max-filesize 1048576 --proto '=https' --output "$locale" "$locale_url"
        if [[ $(digest "$locale") != "$locale_sha256" ]]; then
            echo 'Perl Locale::Maketext::Simple checksum mismatch' >&2
            exit 1
        fi
        mkdir "$proof/locale"
        # shellcheck disable=SC2016
        unit locale "$shell" -c 'tar -xf "$1" --strip-components=1 -C "$2" \
            Locale-Maketext-Simple-0.21/lib/Locale/Maketext/Simple.pm' locale "$locale" "$proof/locale"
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
