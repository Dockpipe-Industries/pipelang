#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Build the selected native binding in a fresh proof. The caller verifies the
# installed SDK and owns containment. Never search the host for a provider.
set -euo pipefail
export LC_ALL=C

sdk=$1
proof=$2
target=$3
provider=$4
shift 4
build="$proof/tls-build"
output="$proof/provider"
tls=modules/tls
[[ "$sdk" == /* && "$proof" == /* ]]
source workflows/tls.stream/assets/scripts/binding-tools.sh
if ! binding_tools "$target"; then
    echo "Unexpected native TLS target: $target. Check host architecture and compiler selection." >&2
    exit 2
fi

mkdir "$build" "$proof/tls-sdk"
mkdir "$build/include" "$proof/tls-sdk/lib"

digest() {
    sha256sum < "$1" | cut -d' ' -f1
}

verify() {
    local path=$1 expected=$2
    if [[ ! -f "$path" || -L "$path" || ! "$expected" =~ ^[a-f0-9]{64}$ || "$(digest "$path")" != "$expected" ]]; then
        echo "TLS input digest mismatch: $path" >&2
        exit 1
    fi
}

# Hash the original inventory before parsing. Normalize only its record
# terminators, never the contents of the headers or archives being checked.
check_inventory() (
    cd "$1" || exit 1
    sed $'s/\r$//' SHA256SUMS | sha256sum --check --strict -
)

# Admit a private copy of exactly the files that will be consumed. A valid
# inventory with a missing or duplicated required entry is insufficient.
copy_pinned() {
    local prefix=$1 relative=$2 destination=$3 pin
    # GNU checksum records use a space for text or '*' for binary files.
    # Compare the full path so neither whitespace nor a prefix can alias it.
    pin=$(awk -v entry="$relative" '
        { sub(/\r$/, "") }
        substr($0, 65, 2) ~ /^ [ *]$/ && substr($0, 67) == entry {
            print substr($0, 1, 64)
        }
    ' "$prefix/SHA256SUMS")
    [[ "$pin" =~ ^[a-f0-9]{64}$ ]] || {
        echo "Missing or ambiguous TLS input: $relative" >&2
        exit 1
    }
    cp -- "$prefix/$relative" "$destination"
    verify "$destination" "$pin"
}

manifest="$sdk/share/pipelang-model/sdk-manifest.json"
streams=share/pipelang-model/native/byte-streams/libpipelang_byte_streams.a
stream_pin=$(jq -er --arg file "$streams" '
    select(.protocol == "pipelang.native-model-sdk.v1" and .version == "0.1.0")
    | .files[] | select(.path == $file) | .sha256
' "$manifest")
cp "$sdk/$streams" "$build/streams.a"
verify "$build/streams.a" "$stream_pin"

flags=(-std=c++20 -Wall -Wextra -Wpedantic -Werror
    "-I$tls/$provider/native-binding" "-I$tls/include" "-I$tls/byte-streams/include"
    "-I$build/include" "-I$sdk/include")
compile() {
    local source=$1 object=$2
    "$cxx" "${flags[@]}" -c "$source" -o "$build/$object.o"
}

# The binding is first in both link orders and alone owns the TLS operations.
write_manifest() {
    local directory=$1
    shift
    (
        cd "$directory"
        sha256sum -- "$@" | jq -Rs --arg target "$target" '
            {
                abi: "pipelang.native-dependency.v1",
                target: $target,
                nonblocking_operations: ["tls_abort"],
                archives: (split("\n") | map(select(length > 0) | sub("\r$"; "") |
                    {path: .[66:], sha256: .[:64], operations: []}))
            }
            | .archives[0].operations = [
                "tls_prepare_server", "tls_connect", "tls_accept", "tls_read",
                "tls_write", "tls_close", "tls_abort", "tls_digest"
            ]
        '
    ) | bash workflows/tls.stream/assets/scripts/provider-services.sh
}

case "$provider" in
    openssl)
        openssl=$1
        [[ "$openssl" == /* ]]
        if [[ "$target" != linux-* && -z "${4:-}" ]]; then
            echo "Missing OpenSSL header inventory digest for $target" >&2
            exit 2
        fi
        cp "$openssl/lib/libssl.a" "$openssl/lib/libcrypto.a" "$output/"
        verify "$output/libssl.a" "$2"
        verify "$output/libcrypto.a" "$3"

        cp -R "$openssl/include/openssl" "$build/include/"
        source workflows/tls.stream/assets/scripts/openssl-headers.sh
        openssl_headers "$build/include" > "$build/headers.sha256"

        # Existing static-provider callers only supplied the archive pins.
        # Other configurations must supply the producer's header inventory digest.
        header_pin=${4:-471a4ff730b8980a167de64be0335c33d02aa1c5c8847f5974cc7f51190ed1f5}
        verify "$build/headers.sha256" "$header_pin"
        grep -Eq '^# *define OPENSSL_VERSION_STR +"3\.5\.10"$' "$build/include/openssl/opensslv.h"

        # The transfer adapter must use the same admitted headers and archive.
        mkdir "$build/lib"
        cp "$output/libcrypto.a" "$build/lib/libcrypto.a"
        verify "$build/lib/libcrypto.a" "$3"
        ;;
    rustls)
        rustls=$1
        crypto=$3
        [[ "$rustls" == /* && "$crypto" == /* ]]
        verify "$rustls/SHA256SUMS" "$2"
        verify "$crypto/SHA256SUMS" "$4"
        check_inventory "$rustls"
        check_inventory "$crypto"

        copy_pinned "$rustls" include/rustls.h "$build/include/rustls.h"
        copy_pinned "$rustls" lib/librustls_ffi.a "$build/rustls.a"
        copy_pinned "$crypto" include/pipelang_crypto.h "$build/include/pipelang_crypto.h"
        copy_pinned "$crypto" include/pipelang_crypto_stream.h "$build/include/pipelang_crypto_stream.h"
        copy_pinned "$crypto" lib/libpipelang_crypto.a "$build/crypto.a"

        verify "$rustls/SHA256SUMS" "$2"
        verify "$crypto/SHA256SUMS" "$4"
        flags+=(-DDEFINE_AWS_LC_RS)
        ;;
    *) exit 2 ;;
esac

compile "$tls/native-binding/Dependency.cpp" Dependency
compile "$tls/byte-streams/TlsByteStream.cpp" TlsByteStream

if [[ "$provider" == openssl ]]; then
    compile "$tls/openssl/src/TlsStream.cpp" TlsStream
    compile "$tls/openssl/src/Credentials.cpp" Credentials
    lib="$proof/tls-sdk/lib"
    "$archiver" rcs "$lib/libpipelang_tls.a" "$build/Credentials.o" "$build/TlsStream.o"
    "$archiver" rcs "$lib/libpipelang_tls_native.a" "$build/Dependency.o"
    "$archiver" rcs "$lib/libpipelang_tls_byte_streams.a" "$build/TlsByteStream.o"
    cp "$lib/"*.a "$output/"
    cp "$build/streams.a" "$output/libpipelang_byte_streams.a"
    verify "$output/libpipelang_byte_streams.a" "$stream_pin"
    verify "$output/libssl.a" "$2"
    verify "$output/libcrypto.a" "$3"
    write_manifest "$output" libpipelang_tls_native.a libpipelang_tls.a libpipelang_tls_byte_streams.a \
        libpipelang_byte_streams.a libssl.a libcrypto.a > "$build/openssl-native.json"
    mv "$build/openssl-native.json" "$proof/openssl-native.json"
else
    compile "$tls/rustls/native-binding/TlsStream.cpp" TlsStream
    compile "$tls/rustls/native-binding/RustlsConfig.cpp" RustlsConfig
    "$archiver" rcs "$build/binding.a" "$build/Dependency.o" "$build/TlsByteStream.o" \
        "$build/RustlsConfig.o" "$build/TlsStream.o"

    # Publish the complete immutable set and its current selection together.
    stage="$build/tls-rustls"
    mkdir "$stage" "$proof/tls-sdk/lib/pipelang"
    archives=()
    for stem in binding streams rustls crypto; do
        pin=$(digest "$build/$stem.a")
        name="$stem-$pin.a"
        mv "$build/$stem.a" "$stage/$name"
        cp "$stage/$name" "$output/$name"
        verify "$output/$name" "$pin"
        archives+=("$name")
    done
    write_manifest "$stage" "${archives[@]}" > "$stage/native.json"
    cp "$stage/native.json" "$stage/native-$(digest "$stage/native.json").json"
    test ! -e "$proof/tls-sdk/lib/pipelang/tls-rustls"
    mv "$stage" "$proof/tls-sdk/lib/pipelang/tls-rustls"
fi
