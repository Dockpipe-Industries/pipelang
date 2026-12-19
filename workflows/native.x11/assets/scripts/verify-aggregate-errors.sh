#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
proof=$3
llc=${6:?Select the installed LLVM compiler}
assets=$(cd "$(dirname "$0")/../aggregate-error-projection" && pwd -P)
native="$sdk/share/pipelang-model/native-application"
compiler="$native/pipelang-objectc"
mkdir -p "$proof/results"
work="$proof/results"
common=(--project-root "$assets" --source-root src --project-entry Owner.pipe)
"$compiler" "${common[@]}" --entry AggregateProjectionProof.Owner \
    --cpp-owner "$assets/Owner.json" --output "$work/Owner.cpp"
for profile in debug release; do
    flags=(-O0 -g)
    if [[ "$profile" == release ]]; then
        flags=(-O2)
    fi
    "$compiler" "${common[@]}" --entry AggregateProjectionProof.Owner.Ping \
        --host-symbol aggregate_projection_owner --host-method Fail --host-method Faults \
        --host-method Callback --host-method Accept --host-method InvokeReturned --host-method Cancel \
        --host-method BadCancel --host-method NegativeZeroCancel --target linux-x64 \
        --profile "$profile" --llc "$llc" --output "$work/owner-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread "${flags[@]}" \
        -I"$sdk/include" -I"$assets" "$work/Owner.cpp" "$assets/TemporaryAggregateErrorTest.cpp" \
        "$work/owner-$profile.o" "$native/libpipelang_native_app_runtime.a" \
        -ldl -o "$work/aggregate-$profile"
    timeout 20 "$work/aggregate-$profile"
    printf 'Aggregate error and owned host value projection passed (%s).\n' "$profile"
done

reject() {
    local filter=$1 diagnostic=$2
    jq "$filter" "$assets/Owner.json" > "$work/invalid.json"
    if "$compiler" "${common[@]}" --entry AggregateProjectionProof.Owner \
        --cpp-owner "$work/invalid.json" --output "$work/invalid.cpp" > "$work/refusal.log" 2>&1; then
        printf 'Invalid aggregate mapping accepted: %s\n' "$filter" >&2
        exit 1
    fi
    rg -Fq "$diagnostic" "$work/refusal.log"
    test ! -e "$work/invalid.cpp"
}
reject 'del(.error)' 'expected a typed code and message record'
reject 'del(.error.fields.taskFaults)' 'incomplete aggregate service error fields'
reject '.error.fields.extra = {"member":"extra","default":"empty"}' 'incomplete aggregate service error fields'
reject '.error.fields.taskFaults.default = "zero"' 'aggregate error default does not match its field type'
reject '.error.code.getter = "code"' 'expected a getter or a data member'
reject '.error.unknown = true' 'aggregate service error'
reject '.error.type = "bad()"' 'invalid C++ owner identifier'

mkdir -p "$work/refused/src"
cp "$assets/refused/"*.pipe "$work/refused/src/"
if "$compiler" --project-root "$work/refused" --source-root src --project-entry WidgetOwner.pipe \
    --entry AggregateReferenceRefusal.WidgetOwner.Fetch --host-symbol aggregate_reference_refused \
    --target linux-x64 --profile debug --llc "$llc" --output "$work/refused.o" \
    > "$work/refused.log" 2>&1; then
    printf 'Unshareable receiver crossed an owned host boundary\n' >&2
    exit 1
fi
rg -Fq 'host interfaces cannot return owner-confined object references' "$work/refused.log"
test ! -e "$work/refused.o"
cat "$work/refused.log"
