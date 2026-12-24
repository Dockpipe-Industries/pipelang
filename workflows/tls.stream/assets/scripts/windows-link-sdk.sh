#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
source workflows/tls.stream/assets/scripts/binding-tools.sh

runtime=$1
tool=$2
link=$3
target=$4
binding_tools "$target"
case "$target" in
    windows-x64) machine=x86_64 ;;
    windows-arm64) machine=aarch64 ;;
    *) exit 2 ;;
esac
mkdir "$link" "$link/link"
cp "$runtime/libpipelang_native_app_runtime.a" "$link/link/"
for name in crt2.o crtbegin.o crtend.o libc++.a libmingw32.a libunwind.a libmoldname.a \
    libmingwex.a libmsvcrt.a libpthread.a libadvapi32.a libshell32.a libuser32.a \
    libkernel32.a libws2_32.a libntdll.a libcrypt32.a libbcrypt.a \
    libuserenv.a libsynchronization.a libbcryptprimitives.a; do
    source_path=$("$cxx" "-print-file-name=$name" | tr -d '\r')
    [[ "$source_path" != "$name" && -f "$source_path" ]]
    cp "$source_path" "$link/link/$name"
done
resource=$("$cxx" -print-resource-dir | tr -d '\r')
cp "$resource/lib/windows/libclang_rt.builtins-$machine.a" "$link/link/"
"$tool" manifest --prefix "$link" --manifest "$link/link-sdk.json" --roots link
