#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
link_sdk=${4:?}
link_digest=${5:?}
llc=${6:?}
assets=$(cd "$(dirname "$0")/../dependent-output" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
library="$sdk/share/pipelang-model/libraries/native"
mkdir -p "$work/app/src"
cp "$assets/Entry.pipe" "$work/app/src/"
checksum() {
    sha256sum "$1" | cut -d ' ' -f 1
}
/usr/bin/jq -n --arg root "$library" --arg digest "$(checksum "$library/library.json")" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{root: $root, descriptor: "library.json", sha256: $digest}]
}' > "$work/libraries.json"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -I"$assets" \
    -c "$assets/TemporaryDependentProvider.cpp" -o "$work/provider.o"
entries=(ParentStart ParentFrame ParentStop DependentStart DependentFrame Stats)
operations=(dep_parent_start dep_parent_frame dep_parent_stop dep_child_start dep_child_frame dep_stats)
for profile in debug release; do
    objects=("$work/provider.o")
    for index in "${!entries[@]}"; do
        entry=${entries[$index]}
        operation=${operations[$index]}
        "$compiler" --source "$assets/$entry.pipe" --entry "NativeProof.DependentOutput.$entry.Run" \
            --target linux-x64 --profile "$profile" --output "$work/$entry.o" \
            --c-interop-cxx "$cxx" --c-interop-symbol "checked_$operation" \
            --c-interop-operation "$operation" --c-interop-include "$sdk/include" --c-interop-include "$assets"
        objects+=("$work/$entry.o")
    done
    /usr/bin/ar rcs "$work/operations.a" "${objects[@]}"
    /usr/bin/jq -n --arg digest "$(checksum "$work/operations.a")" '{
        abi: "pipelang.native-dependency.v1",
        target: "linux-x64",
        cleanup_operations: ["dep_parent_stop", "dep_child_frame"],
        archives: [{path: "operations.a", sha256: $digest, operations: [
            "dep_parent_start", "dep_parent_frame", "dep_parent_stop", "dep_child_start", "dep_child_frame", "dep_stats"]}]
    }' > "$work/native.json"
    "$sdk/bin/pipelang" build --project-root "$work/app" --source-root src --project-entry Entry.pipe \
        --entry DependentOutputProof.Entry.Run --source-libraries "$work/libraries.json" \
        --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld \
        --native-dependencies "$work/native.json" --native-dependencies-sha256 "$(checksum "$work/native.json")" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$work/proof-$profile"
    result=$(env -i "$work/proof-$profile")
    if [[ "$result" != 0 ]]; then
        printf 'Dependent parent retention failed at step %s (%s)\n' "$result" "$profile" >&2
        exit 1
    fi
    printf 'Real registry dependent siblings, rollback, parent exclusion and reverse teardown passed (%s).\n' "$profile"
done
for entry in DependentStart; do
    if "$compiler" --source "$assets/$entry.pipe" --entry "NativeProof.DependentOutput.$entry.Run" \
        --target linux-x64 --profile debug --output "$work/direct-$entry.o" \
        --c-interop-cxx "$cxx" --c-interop-symbol direct_dependent \
        --c-interop-include "$sdk/include" --c-interop-include "$assets" > "$work/direct-$entry.log" 2>&1; then
        printf 'Unexpected dependent raw-entry admission: %s\n' "$entry" >&2
        exit 1
    fi
    grep -E 'checked (parent )?operation' "$work/direct-$entry.log"
    test ! -e "$work/direct-$entry.o"
done
"$compiler" --source "$assets/DependentFrame.pipe" --entry NativeProof.DependentOutput.DependentFrame.Run \
    --target linux-x64 --profile debug --output "$work/direct-frame.o" \
    --c-interop-cxx "$cxx" --c-interop-symbol direct_frame \
    --c-interop-include "$sdk/include" --c-interop-include "$assets"
printf 'Dependent checked-operation-only admission passed.\n'
