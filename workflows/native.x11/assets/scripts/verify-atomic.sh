#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../atomic" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
runtime="$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a"
mkdir -p "$work"
compile_atomic() {
    local source=$1 entry=$2 symbol=$3 operation=$4 profile=$5 output=$6
    local -a options=()
    if [[ "$operation" != none ]]; then
        options+=(--c-interop-operation "$operation")
    fi
    "$compiler" --source "$source" --entry "NativeProof.Atomic.$entry.Run" \
        --target linux-x64 --profile "$profile" --output "$output" \
        --c-interop-symbol "$symbol" --c-interop-cxx "$cxx" \
        --c-interop-include "$sdk/include" --c-interop-include "$assets" "${options[@]}"
}
for profile in debug release; do
    compile_atomic "$assets/AtomicStart.pipe" AtomicStart atomic_start atomic_start_op "$profile" "$work/start-$profile.o"
    compile_atomic "$assets/AtomicFrame.pipe" AtomicFrame atomic_frame atomic_frame_op "$profile" "$work/frame-$profile.o"
    compile_atomic "$assets/probes/SizeInputProbe.pipe" SizeInputProbe atomic_size atomic_size_op "$profile" "$work/size-$profile.o"
    compile_atomic "$assets/probes/UnsignedLongProbe.pipe" UnsignedLongProbe atomic_unsigned_long none "$profile" "$work/unsigned-$profile.o"
    compile_atomic "$assets/probes/SignedIntProbe.pipe" SignedIntProbe atomic_signed_int none "$profile" "$work/signed-$profile.o"
    generic_objects=("$work/start-$profile.o" "$work/frame-$profile.o" "$work/size-$profile.o" "$work/unsigned-$profile.o" "$work/signed-$profile.o")
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" -I "$assets" \
        "$assets/TemporaryAtomicLeaseTest.cpp" "${generic_objects[@]}" "$runtime" -ldl -o "$work/atomic-$profile"
    env -i "$work/atomic-$profile"
    file_objects=()
    for operation in Open Write Sync Close Remove Rename End; do
        object="$work/file-${operation,,}-$profile.o"
        compile_atomic "$assets/File$operation.pipe" "File$operation" "file_${operation,,}" \
            "file_${operation,,}_op" "$profile" "$object"
        file_objects+=("$object")
    done
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" \
        "$assets/TemporaryFileReplacementTest.cpp" "${file_objects[@]}" "$runtime" -ldl -o "$work/files-$profile"
    mkdir "$work/files-$profile-data"
    env -i "$work/files-$profile" "$work/files-$profile-data"
done

refuse_atomic() {
    local label=$1 source=$2 entry=$3 diagnostic=$4 operation=${5:-refused_atomic_op}
    if compile_atomic "$source" "$entry" refused_atomic "$operation" release "$work/$label.o" > "$work/$label.log" 2>&1; then
        printf 'Unexpected acceptance of atomic lifetime control %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/$label.log"
    test ! -e "$work/$label.o"
}
sed 's/toCULong(bytes.Length)/toCULong(1)/' "$assets/probes/SizeInputProbe.pipe" > "$work/length.pipe"
refuse_atomic length "$work/length.pipe" SizeInputProbe 'byte input requires its matching Length argument'
sed 's/public static cint Run(cuint value/public static cint Run(cint value/' \
    "$assets/probes/UnsignedLongProbe.pipe" > "$work/widen-type.pipe"
refuse_atomic widen-type "$work/widen-type.pipe" UnsignedLongProbe 'toCULong requires a signed C long or unsigned C int' none
refuse_atomic active-scope "$assets/ActiveScopeRefusal.pipe" ActiveScopeRefusal \
    'partial lease release requires no active native resource scopes'
sed -e 's/cint length = AtomicNameLength(leaseCString(lease));/return leaseCString(lease);/' \
    -e '/return length;/d' "$assets/probes/StorageBorrowProbe.pipe" > "$work/storage-escape.pipe"
refuse_atomic storage-escape "$work/storage-escape.pipe" StorageBorrowProbe \
    'C calls require a separate statement or scalar initializer'
sed 's/Lease<AtomicAcquire>/LeaseStart<AtomicAcquire>/' \
    "$assets/probes/PartialLeaseProbe.pipe" > "$work/start-context.pipe"
refuse_atomic start-context "$work/start-context.pipe" PartialLeaseProbe \
    'retained storage operation requires a live signed frame lease outside a borrow'
