#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../retained" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
compile_retained() {
    local source=$1 entry=$2 symbol=$3 operation=$4 profile=$5 output=$6
    "$compiler" --source "$source" --entry "NativeProof.Retained.$entry.Run" \
        --target linux-x64 --profile "$profile" --output "$output" \
        --c-interop-symbol "$symbol" --c-interop-operation "$operation" \
        --c-interop-cxx "$cxx" --c-interop-include "$sdk/include" --c-interop-include "$assets"
}
for profile in debug release; do
    compile_retained "$assets/RetainedStart.pipe" RetainedStart retained_start retained_start_op "$profile" "$work/start-$profile.o"
    compile_retained "$assets/RetainedFrame.pipe" RetainedFrame retained_frame retained_frame_op "$profile" "$work/frame-$profile.o"
    compile_retained "$assets/RetainedUnsafe.pipe" RetainedUnsafe retained_unsafe retained_unsafe_op "$profile" "$work/unsafe-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" -I "$assets" \
        "$assets/TemporaryRetainedTest.cpp" "$work/start-$profile.o" "$work/frame-$profile.o" \
        "$work/unsafe-$profile.o" -ldl -o "$work/retained-$profile"
    env -i "$work/retained-$profile"
    compile_retained "$assets/ActualFileStart.pipe" ActualFileStart actual_file_start actual_file_start_op "$profile" "$work/actual-start-$profile.o"
    compile_retained "$assets/ActualFileFrame.pipe" ActualFileFrame actual_file_frame actual_file_frame_op "$profile" "$work/actual-frame-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" \
        "$assets/TemporaryActualFileTest.cpp" "$work/actual-start-$profile.o" "$work/actual-frame-$profile.o" \
        "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" -ldl -o "$work/actual-$profile"
    mkdir "$work/files-$profile"
    env -i "$work/actual-$profile" "$work/files-$profile"
done
refuse_retained() {
    local label=$1 diagnostic=$2 entry=${3:-RetainedStart}
    if compile_retained "$work/$label.pipe" "$entry" refused_retained refused_retained_op release \
        "$work/$label.o" > "$work/$label.log" 2>&1; then
        printf 'Unexpected acceptance of retained cleanup control %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/$label.log"
    test ! -e "$work/$label.o"
}
sed 's/RetainedClose(handle);/RetainedClose(mode);/' "$assets/RetainedStart.pipe" > "$work/identity.pipe"
refuse_retained identity 'unknown or expired C interop name mode'
sed -e '/FixedArray<cchar, 32> name/a\        FixedArray<cchar, 32> other = zeroed();' \
    -e 's/RetainedRemove(asCString(name))/RetainedRemove(asCString(other))/' \
    "$assets/RetainedStart.pipe" > "$work/storage.pipe"
refuse_retained storage 'composite cleanup must release the same local character buffer'
sed 's/RetainedRemove(asCString(name))/RetainedRemove("unrelated")/' \
    "$assets/RetainedStart.pipe" > "$work/literal.pipe"
refuse_retained literal 'composite cleanup must release the same local character buffer'

cp "$assets/UnretainedName.pipe" "$work/unretained-name.pipe"
refuse_retained unretained-name 'CString release requires retained composite cleanup' UnretainedName
