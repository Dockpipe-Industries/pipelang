#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../records" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
compile_memory() {
    "$compiler" --source "$1" --entry NativeProof.FixedRecordFields.Run --target linux-x64 \
        --profile "$2" --output "$3" --c-interop-symbol read_memory \
        --c-interop-cxx "$cxx" --c-interop-include "$assets"
}
for profile in debug release; do
    compile_memory "$assets/FixedRecordFields.pipe" "$profile" "$work/memory-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread -I"$assets" \
        "$assets/TemporaryFixedRecordFieldsTest.cpp" "$work/memory-$profile.o" -o "$work/memory-$profile"
    "$work/memory-$profile"
done

reject_memory() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/$label.pipe"
    local object="$work/$label.o"
    local log="$work/$label.log"
    sed "$rewrite" "$assets/FixedRecordFields.pipe" > "$source"
    if compile_memory "$source" release "$object" > "$log" 2>&1; then
        printf 'Unexpected fixed record array acceptance: %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}
reject_memory pointer-row 's/cuint propertyFlags = 0;/Ptr<cuint> propertyFlags = 0;/' \
    'C array field requires scalar elements or scalar-only record elements'
reject_memory nested-array 's/cuint propertyFlags = 0;/cuint propertyFlags[1] = 0;/' \
    'C array field requires scalar elements or scalar-only record elements'
reject_memory mutable-row 's/flags = properties.memoryTypes.At(index).propertyFlags;/properties.memoryTypes.At(index).propertyFlags = toCUInt(4);/' \
    'assignment requires writable scalar storage'
reject_memory escape-row 's/return 0;/return properties.memoryTypes.At(index);/' \
    'native references and borrows cannot escape as values'
reject_memory alias-row 's/return 0;/return addressOf(properties.memoryTypes.At(index));/' \
    'addressOf requires mutable native record storage or a scalar local'
reject_memory wrong-index 's/At(index)/At(toCUInt(index))/g' \
    'At requires a live native view and cint index'
reject_memory layout-extent 's/memoryTypes\[32\]/memoryTypes[31]/' \
    'C layout mismatch for MemoryProperties.memoryTypes'
printf 'Fixed record fields passed scalar and enum reads, checked endpoints, rollback and refusals.\n'
