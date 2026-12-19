#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
link_sdk=${4:?}
link_digest=${5:?}
llc=${6:?}
assets=$(cd "$(dirname "$0")/../retained-slots" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
library="$sdk/share/pipelang-model/libraries/native"
mkdir -p "$work/app/src"
cp "$assets/Entry.pipe" "$work/app/src/"
checksum() {
    sha256sum "$1" | cut -d ' ' -f 1
}
/usr/bin/jq -n --arg root "$library" --arg digest "$(checksum "$library/library.json")" '{
    protocol: "pipelang.source-library-references.v1",
    libraries: [{root:$root,descriptor:"library.json",sha256:$digest}]
}' > "$work/libraries.json"
"$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -I"$assets" \
    -c "$assets/TemporaryRetainedProvider.cpp" -o "$work/provider.o"
entries=(DeviceStart DeviceFrame PoolStart PoolFrame PoolFrameThree PoolList WrongSchema Stats)
operations=(slots_device_start slots_device_frame slots_pool_start slots_frame slots_three slots_list slots_schema slots_stats)
compile_slots() {
    "$compiler" --source "$1" --entry "NativeProof.RetainedSlots.$2.Run" \
        --target linux-x64 --profile "$profile" --output "$3" --c-interop-cxx "$cxx" \
        --c-interop-symbol checked_slots --c-interop-operation "$4" \
        --c-interop-include "$sdk/include" --c-interop-include "$assets"
}
for profile in debug release; do
    objects=("$work/provider.o")
    for index in "${!entries[@]}"; do
        entry=${entries[$index]}
        operation=${operations[$index]}
        # C entry symbols must also be unique when the objects share one archive.
        "$compiler" --source "$assets/$entry.pipe" --entry "NativeProof.RetainedSlots.$entry.Run" \
            --target linux-x64 --profile "$profile" --output "$work/$entry.o" --c-interop-cxx "$cxx" \
            --c-interop-symbol "checked_$operation" --c-interop-operation "$operation" \
            --c-interop-include "$sdk/include" --c-interop-include "$assets"
        objects+=("$work/$entry.o")
    done
    /usr/bin/ar rcs "$work/operations.a" "${objects[@]}"
    /usr/bin/jq -n --arg digest "$(checksum "$work/operations.a")" '{
        abi:"pipelang.native-dependency.v1",target:"linux-x64",
        cleanup_operations:["slots_frame","slots_device_frame"],
        archives:[{path:"operations.a",sha256:$digest,operations:[
            "slots_device_start","slots_device_frame","slots_pool_start","slots_frame","slots_three","slots_list","slots_schema","slots_stats"]}]
    }' > "$work/native.json"
    "$sdk/bin/pipelang" build --project-root "$work/app" --source-root src --project-entry Entry.pipe \
        --entry RetainedSlotsProof.Entry.Run --source-libraries "$work/libraries.json" \
        --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld \
        --native-dependencies "$work/native.json" --native-dependencies-sha256 "$(checksum "$work/native.json")" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$work/proof-$profile"
    result=$(env -i "$work/proof-$profile")
    if [[ "$result" != 0 ]]; then
        printf 'Retained parent-owned slots failed at step %s (%s)\n' "$result" "$profile" >&2
        exit 1
    fi
    printf 'Fixed and counted batches, retry, publication, bounds, retirement and parent release passed (%s).\n' "$profile"
done
profile=debug
reject_slots() {
    local name=$1 expected=$2 mutation=$3
    local stem="$work/refuse-$name"
    local entry=${4:-PoolFrame}
    sed "$mutation" "$assets/$entry.pipe" > "$stem.pipe"
    if compile_slots "$stem.pipe" "$entry" "$stem.o" invalid_slots > "$stem.log" 2>&1; then
        printf 'Unexpected retained slot admission: %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}
reject_slots counted-owner 'counted output requires its owning pair' \
    '/cint ListCommands/s/Ptr<Pool>/Ptr<Device>/; /listed = ListCommands/s/lease.Child/lease.Owner/' PoolList
reject_slots signed-capacity 'invalid or duplicate C parameter commands' 's/Ref<cuint>/Ref<cint>/' PoolList
reject_slots zero-extent 'invalid or duplicate C parameter commands' 's/Ptr<Command>,2/Ptr<Command>,0/g'
reject_slots excessive-extent 'invalid or duplicate C parameter commands' 's/Ptr<Command>,2/Ptr<Command>,65/g'
reject_slots missing-count 'checked count binding' '/request.count.SetOutputCount(commands);/d'
reject_slots duplicate-count 'exactly one count binding' '/request.count.SetOutputCount(commands);/a\            request.count.SetOutputCount(commands);'
reject_slots wrong-count-type 'SetOutputCount requires a direct local count field' 's/cuint count/float count/'
reject_slots wrong-pool 'matching opaque pointer field' 's/request.pool, lease.Child/request.pool, lease.Owner/'
reject_slots raw-escape 'C local requires its exact scalar type' '/cint value = InspectCommand/i\            Ptr<Command> escaped = commands.At(0);'
reject_slots late-read 'cannot be read after parent retirement' '/cint value = InspectCommand/i\            endLease(lease);'
reject_slots unowned-init 'require retainedSlots with a live owning frame' 's/commands = retainedSlots(lease)/commands = zeroed()/'
reject_slots capacity 'retained slots exceed the native 16384-byte storage limit' \
    '/layout AllocationInfo/i\    layout BudgetCell(4,4) { cint value = 0; }
     /RetainedOut<FixedArray<Ptr<Command>,2>> commands =/i\        FixedArray<BudgetCell,4090> reserve = zeroed();'
printf 'Retained slots contract refusals passed.\n'
