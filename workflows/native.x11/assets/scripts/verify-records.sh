#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

sdk=$1
cxx=$2
work=$3
assets=$(cd "$(dirname "$0")/../records" && pwd -P)
compiler="$sdk/share/pipelang-model/native-application/pipelang-objectc"
mkdir -p "$work"
/bin/bash "$(dirname "$0")/verify-fixed-record-fields.sh" "$sdk" "$cxx" "$work/fixed-record-fields"
compile_records() {
    "$compiler" --source "$1" --entry NativeProof.Records.Run --target linux-x64 \
        --profile "$2" --output "$3" --c-interop-symbol read_rows \
        --c-interop-cxx "$cxx" --c-interop-include "$assets"
}
for profile in debug release; do
    compile_records "$assets/Records.pipe" "$profile" "$work/$profile.o"
    "$compiler" --source "$assets/Refill.pipe" --entry NativeProof.Refill.Run --target linux-x64 \
        --profile "$profile" --output "$work/refill.o" --c-interop-symbol refill_rows \
        --c-interop-cxx "$cxx" --c-interop-include "$assets"
    "$compiler" --source "$assets/VoidRecords.pipe" --entry NativeProof.VoidRecords.Run --target linux-x64 \
        --profile "$profile" --output "$work/void.o" --c-interop-symbol read_void_rows \
        --c-interop-cxx "$cxx" --c-interop-include "$assets"
    "$compiler" --source "$assets/EnumRows.pipe" --entry NativeProof.EnumRows.Run --target linux-x64 \
        --profile "$profile" --output "$work/enum.o" --c-interop-symbol read_kind \
        --c-interop-cxx "$cxx" --c-interop-include "$assets"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -pthread "$assets/TemporaryRecords.cpp" \
        "$work/$profile.o" "$work/refill.o" "$work/void.o" "$work/enum.o" -o "$work/test-$profile"
    "$work/test-$profile"
    echo "Bounded record output, publication and rollback passed ($profile)."
done

refuse_records() {
    local name=$1 expression=$2 diagnostic=$3
    sed "$expression" "$assets/Records.pipe" > "$work/$name.pipe"
    if compile_records "$work/$name.pipe" release "$work/$name.o" > "$work/$name.log" 2>&1; then
        echo "Unexpected record acceptance: $name" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$work/$name.log"
    test ! -e "$work/$name.o"
}
refuse_records capacity 's/Row, 2/Row, 2048/' 'native local arrays exceed 16384 bytes'
refuse_records wrong 's/addressOf(count), rows/addressOf(count), capacity/' 'matching zeroed output table'
refuse_records unchecked 's/zeroed()/packetScratch()/' 'packetScratch requires a checked operation'

for profile in debug release; do
    "$compiler" --source "$assets/PacketRows.pipe" --entry NativeProof.PacketRows.Run \
        --target linux-x64 --profile "$profile" --output "$work/packet-$profile.o" \
        --c-interop-symbol checked_packet_rows --c-interop-operation packet_rows \
        --c-interop-cxx "$cxx" --c-interop-include "$assets" --c-interop-include "$sdk/include"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -pthread -I"$sdk/include" \
        "$assets/TemporaryPacketRows.cpp" "$work/packet-$profile.o" -o "$work/packet-$profile"
    "$work/packet-$profile"
    echo "Packet scratch reservation, bounds, alignment and rollback passed ($profile)."
done
