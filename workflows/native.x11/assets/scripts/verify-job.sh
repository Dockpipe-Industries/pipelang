#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
proof=$3
llc=${6:?Select the installed LLVM compiler}
assets=$(cd "$(dirname "$0")/../job" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
work="$proof/results"
mkdir -p "$work"
for profile in debug release; do
    primary=Run
    secondary=Admit
    if [[ "$profile" == debug ]]; then
        primary=Admit
        secondary=Run
    fi
    "$compiler" --project-root "$assets" --source-root src --project-entry Transfer.pipe \
        --entry "QueueProof.Transfer.$primary" --host-symbol queueproof_transfer --host-method "$secondary" --host-method Rejected \
        --target linux-x64 --profile "$profile" --llc "$llc" --output "$work/receiver-$profile.o"
    "$compiler" --project-root "$assets" --source-root src --project-entry Transfer.pipe \
        --entry QueueProof.Transfer --cpp-owner "$assets/Transfer.json" --output "$work/job-$profile.cpp"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -O2 \
        -I "$sdk/include" -I "$assets" "$work/job-$profile.cpp" "$assets/TemporaryQueuedJobTest.cpp" \
        "$work/receiver-$profile.o" "$sdk/share/pipelang-model/native-application/libpipelang_native_app_runtime.a" \
        -ldl -o "$work/job-$profile"
    timeout 25 "$work/job-$profile"
    printf 'Queued source ownership and existing executor/future projection passed (%s).\n' "$profile"
done
refuse() {
    local name=$1 filter=$2 diagnostic=$3
    /usr/bin/jq "$filter" "$assets/Transfer.json" > "$work/$name.json"
    if "$compiler" --project-root "$assets" --source-root src --project-entry Transfer.pipe \
        --entry QueueProof.Transfer --cpp-owner "$work/$name.json" --output "$work/refused-$name.cpp" \
        > "$work/$name.log" 2>&1; then
        printf 'Invalid queued job projection was accepted: %s\n' "$name" >&2
        exit 1
    fi
    cat "$work/$name.log"
    if ! rg -Fq "$diagnostic" "$work/$name.log" || [[ -e "$work/refused-$name.cpp" ]]; then
        printf 'Queued projection refusal changed unexpectedly: %s\n' "$name" >&2
        exit 1
    fi
}
refuse incomplete-enum 'del(.error.fields[0].values.Scheduler)' 'queued job enum mapping must cover every source value'
refuse shadow-helper '.arguments[0].name = "admission"' 'queued job input collides with projection infrastructure'
refuse missing-callback '.callbacks |= .[:-1]' 'queued job callbacks must cover the input interface'
refuse duplicate-input '.arguments += [.arguments[0]]' 'duplicate queued job input'
refuse unknown-input '.callbacks[0].input = "unknown"' 'unknown queued job callback input'
refuse wrong-error '.error.fields[1].kind = "bool"' 'queued job boolean error field mismatch'
refuse wrong-exception '.exception.source = "QueueProof.Fault"' 'queued job contextual exception requires an Error and one to four integers'
refuse zero-budget '.evaluationSteps = 0' 'queued job evaluationSteps must be between 1 and 4194304'
refuse excessive-budget '.evaluationSteps = 4194305' 'queued job evaluationSteps must be between 1 and 4194304'
refuse fractional-budget '.evaluationSteps = 1.5' 'queued job evaluationSteps requires an unsigned integer'
refuse boolean-budget '.evaluationSteps = true' 'queued job evaluationSteps requires an unsigned integer'
