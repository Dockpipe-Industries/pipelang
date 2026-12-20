#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Build the host libraries needed by source-only archive tooling on Linux.
set -euo pipefail
export LC_ALL=C
root=$PWD
work=$1
sdk="$work/sdk"
out="$work/platform"
obj="$work/objects"
zlib="$work/zlib"
mkdir "$obj" "$out" "$zlib"

archive="$work/openssl.tar.gz"
configuration=linux-x86_64
proof="$work/openssl"
mkdir -p "$proof/source"
unit() {
    local name=$1
    shift
    echo "OpenSSL: $name"
    "$@"
}
source workflows/tls.stream/assets/scripts/openssl-build.sh
build_static_openssl

echo "$(jq -r .sha256 modules/archives/zlib.lock.json)  $work/zlib.tar.gz" | sha256sum --check
tar -xf "$work/zlib.tar.gz" --strip-components=1 -C "$zlib"
cp -R modules/archives/library "$work/archives"
cp "$proof/install/lib/libcrypto.a" "$out/"
cp "$zlib/LICENSE" "$out/zlib-LICENSE"
(
    cd "$obj"
    cc -O2 -c -I"$zlib" "$zlib"/{adler32,crc32,deflate,trees,zutil,inflate,inftrees,inffast}.c
    c++ -O2 -std=c++20 -Wall -Wextra -Werror -c -I"$zlib" -I"$sdk/include" -I"$proof/install/include" \
        "$root"/modules/archives/native-binding/{Gzip,Codec}.cpp \
        "$root/modules/platform/native-binding/Platform.cpp" \
        "$root/modules/file-streams/native-binding/FileRange.cpp" \
        "$root/modules/crypto-stream/native-binding/OpenSsl.cpp"
    ar rcs "$out/libArchive.a" Gzip.o Codec.o adler32.o crc32.o deflate.o trees.o zutil.o inflate.o inftrees.o inffast.o
    for library in Platform FileRange OpenSsl; do
        ar rcs "$out/lib$library.a" "$library.o"
    done
)

# Advertise only operations from the reviewed profile, even if a binding
# exports additional entry points. The SDK verifies each archive at link time.
profile="$root/workflows/build/assets/archive-tools.json"
(
    cd "$out"
    jq -r '.archives[].path' "$profile" | while read -r library; do
        sha256sum -- "$library"
    done | jq -Rs --slurpfile profile "$profile" '
        split("\n") | map(select(length > 0) | split("  ") | {key:.[1],value:.[0]}) | from_entries as $hashes |
        $profile[0] | .archives |= map(.sha256 = $hashes[.path])' >host.json
)

runtime="$sdk/share/pipelang-model/native-application"
printf '%s\n' /usr/bin/c++ > "$work/compiler"
bash workflows/native.debug/assets/scripts/stage-runtime-sdk.sh \
    "$runtime/pipelang-objectc" "$runtime/libpipelang_native_app_runtime.a" \
    "$work/link" "$work/compiler" "$sdk/bin/pipelang-sdk-tool"
