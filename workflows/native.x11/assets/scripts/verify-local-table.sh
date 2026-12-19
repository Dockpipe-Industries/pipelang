# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
local_table_source="$assets/LocalTable.pipe"
for profile in debug release; do
    compile_lease "$local_table_source" LocalTable read_local_table "$profile" "$work/local-table-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$assets" \
        "$assets/TemporaryLocalTableTest.cpp" "$work/local-table-$profile.o" -o "$work/local-table-$profile"
    env -i "$work/local-table-$profile"
    printf 'Checked local bit masks and record tables passed in %s\n' "$profile"
done

reject_local_table() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/local-table-$label.pipe"
    local log="$work/local-table-$label.log"
    local object="$work/local-table-$label.o"
    sed "$rewrite" "$local_table_source" > "$source"
    if compile_lease "$source" LocalTable read_local_table release "$object" > "$log" 2>&1; then
        printf 'Unexpected acceptance of local table %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_local_table extent 's/FixedArray<Table, 2>/FixedArray<Table, 3>/' 'table extent'
reject_local_table field 's/Table(First, mask.Length, addressOf(mask))/Table(First, mask.Length, 7)/' 'table field'
reject_local_table bit-type 's/bitMask(LowBit, HighBit, selected)/bitMask(LowBit, HighBit, true)/' 'bitMask requires'
reject_local_table length 's/Submit(addressOf(rows), rows.Length)/Submit(addressOf(rows), 1)/' 'table length'
reject_local_table mismatch 's/First, mask.Length/First, other.Length/' 'table field'
reject_local_table budget 's/FixedArray<Table, 2>/FixedArray<Table, 1024>/' 'native local arrays exceed'
