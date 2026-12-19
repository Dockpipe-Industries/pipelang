#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
proof=$3
llc=${6:?Select the installed LLVM compiler}
assets=$(cd "$(dirname "$0")/../owned-callback" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
work="$proof/results"
mkdir -p "$work"
for profile in debug release; do
    "$compiler" --project-root "$assets" --source-root src --project-entry Receiver.pipe \
        --entry OwnedWorkProof.Receiver.Run --host-symbol owned_work_receiver \
        --host-method Post --host-method Errors --host-method FirstMessage --host-method Forget \
        --host-method FailStaging --host-method HasStaged --target linux-x64 --profile "$profile" \
        --llc "$llc" --output "$work/receiver-$profile.o"
    "$compiler" --project-root "$assets" --source-root src --project-entry RejectedOwner.pipe \
        --entry OwnedWorkProof.RejectedOwner.Run --host-symbol owned_work_rejected \
        --target linux-x64 --profile "$profile" --llc "$llc" --output "$work/rejected-$profile.o"
    for owner in RetainingOwner ExceptionOwner; do
        "$compiler" --project-root "$assets" --source-root src --project-entry "$owner.pipe" \
            --entry "OwnedWorkProof.$owner.Run" --host-symbol "owned_work_$owner" \
            --target linux-x64 --profile "$profile" --llc "$llc" --output "$work/$owner-$profile.o"
    done
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -O2 \
        -I "$sdk/include" "$assets/TemporaryOwnedCallbackTest.cpp" \
        "$work/receiver-$profile.o" "$work/rejected-$profile.o" \
        "$work/RetainingOwner-$profile.o" "$work/ExceptionOwner-$profile.o" \
        "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" \
        -ldl -o "$work/callback-$profile"
    timeout 30 "$work/callback-$profile"
    printf 'Owned callbacks and original captured exceptions passed (%s).\n' "$profile"
done

# Runtime-internal unit: source-private arena layout against the matching installed library.
repository=$(cd "$assets/../../../.." && pwd -P)
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -O2 \
    -I "$sdk/include" -I "$repository/sdk/pipeview/model/native/src" \
    "$assets/TemporaryOwnedCapabilityArenaTest.cpp" \
    "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" \
    -ldl -o "$work/arena"
timeout 30 "$work/arena"

refuse() {
    local name=$1 diagnostic=$2
    mkdir -p "$work/refused-$name/src"
    cp "$assets/refused/$name.pipe" "$work/refused-$name/src/"
    if "$compiler" --project-root "$work/refused-$name" --source-root src --project-entry "$name.pipe" \
        --entry "OwnedWorkProof.$name.Run" --host-symbol owned_work_refused --target linux-x64 \
        --profile debug --llc "$llc" --output "$work/refused-$name.o" > "$work/refused-$name.log" 2>&1; then
        printf 'Invalid owned capability use was accepted: %s\n' "$name" >&2
        exit 1
    fi
    cat "$work/refused-$name.log"
    rg -Fq "$diagnostic" "$work/refused-$name.log"
    test ! -e "$work/refused-$name.o"
}
refuse OutsideCapture 'CapturedException.Capture requires synchronous recovery outside parallel workers'
refuse WrongCapture 'CapturedException.Capture requires the current catch binding'
refuse OuterCapture 'CapturedException.Capture requires the current catch binding'
refuse PureInvocation 'owned callback invocation requires an owner effect outside locks and parallel workers'
refuse IndirectLockedInvocation 'owned callback invocation requires an owner effect outside locks and parallel workers'
refuse LockedInvocation 'owned callback invocation requires an owner effect outside locks and parallel workers'
refuse CallbackQueue 'concurrent collections require owned value payloads'
