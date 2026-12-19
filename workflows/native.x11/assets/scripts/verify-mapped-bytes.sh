#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
link_sdk=${4:?}
link_digest=${5:?}
llc=${6:?}
assets=$(cd "$(dirname "$0")/../mapped-bytes" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
library="$sdk/share/pipelang-model/libraries/native"
mkdir -p "$work/app/src"
cp "$assets/Entry.pipe" "$work/app/src/"
checksum() {
    sha256sum "$1" | cut -d ' ' -f 1
}
/usr/bin/jq -n --arg root "$library" --arg digest "$(checksum "$library/library.json")" '{
    protocol:"pipelang.source-library-references.v1",
    libraries:[{root:$root,descriptor:"library.json",sha256:$digest}]
}' > "$work/libraries.json"

flags=(-std=c++20 -Wall -Wextra -Wpedantic -Werror -UNDEBUG -pthread -I"$sdk/include" -I"$assets")
"$cxx" "${flags[@]}" "$assets/TemporaryMappedBytes.cpp" -o "$work/lifetime"
env -i "$work/lifetime"
"$cxx" "${flags[@]}" -c "$assets/TemporaryMappingProvider.cpp" -o "$work/provider.o"

entries=(DeviceStart DeviceStop AllocationStart AllocationStop MapFrame WriteFrame)
operations=(mapping_open mapping_close mapping_allocate mapping_free mapping_frame mapping_write)
for profile in debug release; do
    objects=("$work/provider.o")
    for index in "${!entries[@]}"; do
        entry=${entries[$index]}
        operation=${operations[$index]}
        "$compiler" --source "$assets/$entry.pipe" --entry "MappingProof.$entry.Run" \
            --target linux-x64 --profile "$profile" --output "$work/$entry.o" \
            --c-interop-cxx "$cxx" --c-interop-symbol "checked_$operation" --c-interop-operation "$operation" \
            --c-interop-include "$sdk/include" --c-interop-include "$assets"
        objects+=("$work/$entry.o")
    done
    /usr/bin/ar rcs "$work/operations.a" "${objects[@]}"
    /usr/bin/jq -n --arg digest "$(checksum "$work/operations.a")" '{
        abi:"pipelang.native-dependency.v1",target:"linux-x64",
        cleanup_operations:["mapping_close","mapping_free"],
        archives:[{path:"operations.a",sha256:$digest,operations:[
            "mapping_open","mapping_close","mapping_allocate","mapping_free","mapping_frame","mapping_write"]}]
    }' > "$work/native.json"
    "$sdk/bin/pipelang" build --project-root "$work/app" --source-root src --project-entry Entry.pipe \
        --entry MappingProof.Entry.Run --source-libraries "$work/libraries.json" \
        --target linux-x64 --profile "$profile" --llc "$llc" --linker /usr/bin/ld \
        --native-dependencies "$work/native.json" --native-dependencies-sha256 "$(checksum "$work/native.json")" \
        --link-sdk "$link_sdk" --link-sdk-sha256 "$link_digest" --output "$work/proof-$profile"
    result=$(env -i "$work/proof-$profile")
    if [[ "$result" != 0 ]]; then
        printf 'Mapped byte proof failed at step %s (%s).\n' "$result" "$profile" >&2
        exit 1
    fi
    printf 'Mapped output retry, bounded writes, stale tickets, rollback and cleanup passed (%s).\n' "$profile"
done

reject_frame() {
    local entry=$1 name=$2 expected=$3 mutation=$4
    local stem="$work/refuse-$name"
    sed "$mutation" "$assets/$entry.pipe" > "$stem.pipe"
    if "$compiler" --source "$stem.pipe" --entry "MappingProof.$entry.Run" \
        --target linux-x64 --profile debug --output "$stem.o" \
        --c-interop-cxx "$cxx" --c-interop-symbol checked_invalid_frame \
        --c-interop-operation invalid_frame --c-interop-include "$sdk/include" \
        --c-interop-include "$assets" > "$stem.log" 2>&1; then
        printf 'Unexpected frame admission for %s\n' "$name" >&2
        exit 1
    fi
    grep -F "$expected" "$stem.log"
    test ! -e "$stem.o"
}

reject_frame MapFrame release 'mapped output requires a release on the exact owning pair' \
    '/release void Unmap/s/Ptr<Allocation>/Ptr<Device>/'
reject_frame MapFrame type 'mapping requires the lease owner and child types' \
    '/acquire Unmap\|release void Unmap/s/Ptr<Allocation>/Ptr<Device>/'
reject_frame MapFrame length 'mapping requires culong length' 's/toCULong(toCUInt(6))/toCUInt(6)/'
reject_frame WriteFrame source 'mapped copy requires a synchronous ByteView' 's/toCULong(toCUInt(2)), input/toCULong(toCUInt(2)), 1/'
