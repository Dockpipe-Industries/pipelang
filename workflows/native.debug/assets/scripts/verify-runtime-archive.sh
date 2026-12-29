#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

compiler=$1
sdk_tool=$2
llc=$3
linker=$4
target=$5
sdk=$6
source=$7
proof=$8
llvm=$(dirname "$llc")
runtime=libpipelang_native_app_runtime.a
case "$target" in
    linux-x64) foreign=aarch64-unknown-linux-gnu ;;
    linux-arm64) foreign=x86_64-unknown-linux-gnu ;;
    windows-x64) foreign=aarch64-pc-windows-msvc ;;
    windows-arm64) foreign=x86_64-pc-windows-msvc ;;
    *) exit 2 ;;
esac

# Rebuild the manifest over a private copy. A digest failure or a diagnostic
# from the linker would not establish compiler admission.
mkdir -p "$proof/sdk"
roots=(pipelang-objectc)
app="$proof/app"
if [[ "$target" == windows-* ]]; then
    roots+=(link)
    runtime="link/$runtime"
    app+=.exe
else
    roots+=("$runtime" crt1.o crti.o crtbeginT.o crtend.o crtn.o libstdc++.a libgcc.a libgcc_eh.a libc.a libm.a)
fi
for root in "${roots[@]}"; do
    cp -R "$sdk/$root" "$proof/sdk/"
done
printf '%s\n' 'define i32 @unused() { ret i32 42 }' |
    "$llc" -filetype=obj "-mtriple=$foreign" -o "$proof/unused-foreign-member.o"
"$llvm/llvm-ar" rcs "$proof/sdk/$runtime" "$proof/unused-foreign-member.o"
manifest="$proof/sdk/link-sdk.json"
"$sdk_tool" manifest --prefix "$proof/sdk" --manifest "$manifest" --roots "${roots[@]}"
digest=$(sha256sum "$manifest" | cut -d ' ' -f 1)

if "$compiler" --source "$source" --entry CollectionsAsync.App.Run --target "$target" --executable \
    --llc "$llc" --linker "$linker" --link-sdk "$proof/sdk" --link-sdk-sha256 "$digest" \
    --output "$app" 2>"$proof/error"; then
    exit 1
fi
grep -F 'runtime member unused-foreign-member.o at offset' "$proof/error" | grep -F "does not match $target"
test ! -e "$app"
test ! -e "$proof/app.pdb"
