#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../filehandle" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
compile_file_handle() {
    local source=$1 entry=$2 symbol=$3 profile=$4 object=$5
    "$compiler" --source "$source" --entry "NativeProof.FileHandle.$entry.Run" \
        --target linux-x64 --profile "$profile" --output "$object" \
        --c-interop-symbol "$symbol" --c-interop-operation "operation_$symbol" \
        --c-interop-cxx "$cxx" --c-interop-include "$sdk/include" --c-interop-include "$assets"
}
for profile in debug release; do
    compile_file_handle "$assets/SignedScope.pipe" SignedScope checked_signed_scope "$profile" "$work/scope-$profile.o"
    compile_file_handle "$assets/MutableStart.pipe" MutableStart checked_mutable_start "$profile" "$work/start-$profile.o"
    compile_file_handle "$assets/SignedFrame.pipe" SignedFrame checked_signed_frame "$profile" "$work/frame-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" -I "$assets" \
        "$assets/TemporarySignedHandleTest.cpp" "$work/scope-$profile.o" "$work/start-$profile.o" \
        "$work/frame-$profile.o" "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" \
        -ldl -o "$work/file-handle-$profile"
    env -i "$work/file-handle-$profile"
done
refuse_file_handle() {
    local label=$1 entry=$2 diagnostic=$3
    local source="$work/$label.pipe" object="$work/$label.o" log="$work/$label.log"
    if compile_file_handle "$source" "$entry" refused_file_handle release "$object" > "$log" 2>&1; then
        printf 'Unexpected acceptance of file handle control %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}
sed 's/return 17/return descriptor/' "$assets/SignedScope.pipe" > "$work/escape.pipe"
refuse_file_handle escape SignedScope 'native references and borrows cannot escape as values'
sed 's/ReleaseSigned(descriptor)/ReleaseSigned(mode)/' "$assets/SignedScope.pipe" > "$work/identity.pipe"
refuse_file_handle identity SignedScope 'release must match the parent owners and acquired unsigned handle'
sed 's/result = InspectSigned(descriptor)/result = ModifyName(addressOf(name), name.Length)/' \
    "$assets/SignedScope.pipe" > "$work/protected-buffer.pipe"
refuse_file_handle protected-buffer SignedScope 'mutable C argument overlaps an acquired resource'
sed 's/copyCString(path)/copyCString(7)/' "$assets/MutableStart.pipe" > "$work/copy-source.pipe"
refuse_file_handle copy-source MutableStart 'copyCString requires a synchronous ByteView'
sed 's/FixedArray<cchar, 16>/FixedArray<cchar, 4097>/' "$assets/MutableStart.pipe" > "$work/copy-bound.pipe"
refuse_file_handle copy-bound MutableStart 'FixedArray extent requires an integer literal between 0 and 4096'
