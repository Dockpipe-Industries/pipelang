#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

if [[ ${1:-} != --inside ]]; then
    : "${PIPELANG_NATIVE_RUNNER:?Select a qualified runner}"
    : "${PIPELANG_NATIVE_RUNNER_SHA256:?Pin the runner}"
    : "${PIPELANG_CONTRACTS_SDK:?Select an installed SDK}"
    : "${PIPELANG_CONTRACTS_SHA256:?Pin the SDK manifest}"
    : "${PIPELANG_CONTRACTS_LLC:?Select LLVM llc}"
    printf '%s  %s\n' "$PIPELANG_NATIVE_RUNNER_SHA256" "$PIPELANG_NATIVE_RUNNER" | sha256sum --check --status
    proof=$(mktemp -d /tmp/pipelang-contracts.XXXXXXXX)
    echo "Contract proof $proof"
    exec "$PIPELANG_NATIVE_RUNNER" job --output "$proof/job" --estate "$proof" --timeout 240 -- \
        /bin/bash "$0" --inside "$proof" "$PIPELANG_NATIVE_RUNNER" "$PIPELANG_CONTRACTS_SDK" \
        "$PIPELANG_CONTRACTS_SHA256" "$PIPELANG_CONTRACTS_LLC"
fi

: "${CONTAINED_JOB_SLICE:?Contract tests require aggregate containment}"
proof=$2
runner=$3
sdk=$4
pin=$5
llc=$6
manifest="$sdk/share/pipelang-model/sdk-manifest.json"
runtime="$sdk/share/pipelang-model/native-application"
tool="$sdk/bin/pipelang-sdk-tool"

unit() {
    local name=$1
    local limit=$2
    shift 2
    if ! "$runner" unit --output "$proof/$name" --estate "$proof" --timeout "$limit" -- "$@"; then
        tail -c 8000 "$proof/$name.output" >&2
        exit 1
    fi
}

unit verify 15 "$tool" verify --prefix "$sdk" --manifest "$manifest" --sha256 "$pin"
command -v c++ > "$proof/compiler.path"
unit link-sdk 30 /bin/bash workflows/native.debug/assets/scripts/stage-runtime-sdk.sh \
    "$runtime/pipelang-objectc" "$runtime/libpipelang_native_app_runtime.a" \
    "$proof/link" "$proof/compiler.path" "$tool"
jq -n --arg pin "$pin" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{sdk_library: "PipeLang.Core", sdk_manifest_sha256: $pin}]
}' > "$proof/references.json"
# Compare the entire scalar code path, including out-of-line helper bodies.
# Identical code and no unresolved symbols rule out extra allocation calls.
for entry in Direct Constrained; do
    unit "compile-$entry" 30 "$runtime/pipelang-objectc" \
        --target linux-x64 --profile release --entry "Equality.Measure.Comparison.$entry" \
        --project-root "$PWD/tests/native-models/equality-codegen" --project-entry Comparison.pipe \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$pin" --llc "$llc" \
        --output "$proof/$entry.o"
    unit "code-$entry" 5 /usr/bin/objcopy -O binary --only-section=.text "$proof/$entry.o" "$proof/$entry.bin"
    test -s "$proof/$entry.bin"
    unit "symbols-$entry" 5 /usr/bin/nm -u "$proof/$entry.o"
    test ! -s "$proof/symbols-$entry.output"
done
cmp "$proof/Direct.bin" "$proof/Constrained.bin"
unit link-measurement 30 /usr/bin/c++ -std=c++20 -O2 tests/native-models/equality-codegen/Measure.cpp \
    "$proof/Direct.o" "$proof/Constrained.o" -o "$proof/measure"
unit measurement 5 "$proof/measure"
cat "$proof/measurement.output"


for profile in debug release; do
    unit "compile-$profile" 30 "$runtime/pipelang-objectc" \
        --executable --target linux-x64 --profile "$profile" --entry Equality.Checks.Entry.Run \
        --project-root "$PWD/tests/native-models/typed-equality" --project-entry Entry.pipe \
        --source-libraries "$proof/references.json" --sdk-prefix "$sdk" \
        --sdk-manifest "$manifest" --sdk-manifest-sha256 "$pin" --llc "$llc" \
        --linker /usr/bin/ld --link-sdk "$proof/link" \
        --link-sdk-sha256 "$(<"$proof/link/link-sdk.sha256")" --output "$proof/consumer-$profile"
    unit "run-$profile" 5 "$proof/consumer-$profile"
done

for profile in debug release; do
    unit "patterns-compile-$profile" 30 "$runtime/pipelang-objectc" \
        --executable --target linux-x64 --profile "$profile" --entry Patterns.Checks.Entry.Run \
        --project-root "$PWD/tests/native-models/constant-patterns" --project-entry Entry.pipe \
        --llc "$llc" --linker /usr/bin/ld --link-sdk "$proof/link" \
        --link-sdk-sha256 "$(<"$proof/link/link-sdk.sha256")" --output "$proof/patterns-$profile"
    unit "patterns-run-$profile" 5 "$proof/patterns-$profile"
done
