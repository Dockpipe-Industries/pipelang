#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Use the admitted copies from build-binding. Do not rediscover host libraries.
set -euo pipefail
sdk=$1
proof=$2
target=$3
source workflows/tls.stream/assets/scripts/binding-tools.sh
binding_tools "$target"
build="$proof/tls-build"
archives=("$proof"/provider/crypto-*.a)
[[ ${#archives[@]} == 1 && -f "${archives[0]}" && ! -L "${archives[0]}" ]]
archive=${archives[0]}
pin=$(sha256sum < "$archive" | cut -d" " -f1)
[[ "$archive" == "$proof/provider/crypto-$pin.a" ]]
flags=(-std=c++20 -Wall -Wextra -Wpedantic -Werror "-I$sdk/include"
    "-I$build/include" -Imodules/crypto-stream/include)
libraries=("$archive")
suffix=
case "$target" in
    windows-*)
        suffix=.exe
        libraries+=(-static -lws2_32 -luserenv -ladvapi32 -lntdll -lbcrypt -lbcryptprimitives -lsynchronization)
        ;;
    linux-*) libraries+=(-ldl -pthread -lm) ;;
esac
"$cxx" "${flags[@]}" -c modules/crypto-stream/native-binding/Dependency.cpp -o "$build/crypto-native.o"
"$cxx" "${flags[@]}" workflows/tls.stream/assets/CryptoStreamConsumer.cpp \
    "$build/crypto-native.o" "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" \
    "${libraries[@]}" -o "$build/crypto-consumer$suffix"
sha256sum "$archive" "$build/crypto-consumer$suffix"
