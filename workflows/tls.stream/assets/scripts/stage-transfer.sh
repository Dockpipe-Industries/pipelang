#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Run from the SDK source root, after staging the pinned OpenSSL provider.
set -euo pipefail
if [[ "$(uname -s)" != Linux ]]; then
    source workflows/tls.stream/assets/scripts/binding-tools.sh
fi

sdk=${PIPELANG_TLS_SDK_PREFIX:?}
openssl=${PIPELANG_TLS_OPENSSL_ROOT:?}
proof=${PIPELANG_TLS_STREAM_PROOF:?}
provider="$proof/provider"
manifest="$proof/openssl-native.json"

cxx=${PIPELANG_TRANSFER_CXX:-/usr/bin/c++}
archiver=${PIPELANG_TRANSFER_AR:-/usr/bin/ar}
[[ "$cxx" == /* && "$archiver" == /* && -x "$cxx" && -x "$archiver" ]]
case "$("$cxx" -dumpmachine)" in
    x86_64-*linux*) target=linux-x64 ;;
    aarch64-*linux*) target=linux-arm64 ;;
    riscv64-*linux-gnu) target=linux-rv64gc-hosted ;;
    arm64-apple-darwin*) target=macos-arm64 ;;
    x86_64-apple-darwin*) target=macos-x64 ;;
    x86_64-*mingw*|x86_64-*windows-gnu*) target=windows-x64 ;;
    aarch64-*mingw*|aarch64-*windows-gnu*) target=windows-arm64 ;;
    *) echo 'Unsupported transfer provider compiler target' >&2; exit 2 ;;
esac

# Compute the SHA-256 digest using the available platform utility.
digest() {
    if command -v sha256sum >/dev/null; then
        sha256sum - < "$1" | cut -d' ' -f1
    else
        shasum -a 256 < "$1" | cut -d' ' -f1
    fi
}

test "$(digest "$provider/libcrypto.a")" = "${PIPELANG_TLS_OPENSSL_CRYPTO_SHA256:?}"
test "$(digest "$openssl/lib/libcrypto.a")" = "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256"
jq -e --arg target "$target" --arg crypto "$PIPELANG_TLS_OPENSSL_CRYPTO_SHA256" '
    .target == $target and .abi == "pipelang.native-dependency.v1" and
    any(.archives[]; .path == "libcrypto.a" and .sha256 == $crypto)
' "$manifest" >/dev/null

# Compile the selected binding and package its object into a static library.
build_archive() {
    local source=$1
    local name=$2
    shift 2
    "$cxx" "$@" -std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror \
        "-I$sdk/include" "-I$openssl/include" -c "$source" -o "$proof/$name.o"
    "$archiver" rcs "$proof/lib$name.a" "$proof/$name.o"
    mv "$proof/lib$name.a" "$provider/"
}

build_archive modules/crypto-stream/native-binding/OpenSsl.cpp OpenSsl
build_archive modules/file-streams/native-binding/FileRange.cpp FileRange
platform_flags=(-DPIPELANG_TRANSFER_PROVIDER)
if [[ ${PIPELANG_TRANSFER_RELEASE_TOOLS:-0} != 1 ]]; then
    platform_flags+=(-DPIPELANG_TRANSFER_CLIENT)
fi
build_archive modules/platform/native-binding/Platform.cpp Platform "${platform_flags[@]}"

jq --arg mac "$(digest "$provider/libOpenSsl.a")" \
    --arg platform "$(digest "$provider/libPlatform.a")" \
    --arg files "$(digest "$provider/libFileRange.a")" '
    .archives = [
        {path: "libPlatform.a", sha256: $platform,
            operations: ["resolve_ipv4", "wait_milliseconds", "current_executable", "system_root", "temporary_directory", "release_directory",
                "write_stdout", "host_target", "archive_program", "physical_directory", "physical_stat", "copy_exclusive", "rename_exclusive", "same_tree", "scratch_tree", "release_tree", "executable_target", "unlink_regular"]},
        {path: "libOpenSsl.a", sha256: $mac,
            operations: ["mac_sha256", "checksum_md5_begin", "digest_begin", "digest_update", "digest_finish"]},
        {path: "libFileRange.a", sha256: $files,
            operations: ["create_output", "write_output", "finish_output",
                "read_range", "exclusive_lock", "file_present", "sync_replacement", "release_lock", "utc_basic"]}
    ] + .archives
' "$manifest" | bash workflows/tls.stream/assets/scripts/provider-services.sh "$manifest" > "$provider/transfer-native.json"
# Grant environment access and signing only to explicitly selected release tools.
if [[ ${PIPELANG_TRANSFER_RELEASE_TOOLS:-0} == 1 ]]; then
    build_archive modules/crypto-stream/native-binding/Signing.cpp Signing
    jq --arg signing "$(digest "$provider/libSigning.a")" '
        (.archives[] | select(.path == "libPlatform.a").operations) +=
            ["unique_directory", "environment_value"] |
        .archives = [
            {path: "libSigning.a", sha256: $signing,
                operations: ["p256_open_env", "p256_sign_sha256"]}
        ] + .archives
    ' "$provider/transfer-native.json" |
        bash workflows/tls.stream/assets/scripts/provider-services.sh "$provider/transfer-native.json" > "$provider/release-native.json"
    mv "$provider/release-native.json" "$provider/transfer-native.json"
fi
printf '%s  %s\n' "$(digest "$provider/transfer-native.json")" "$provider/transfer-native.json"
