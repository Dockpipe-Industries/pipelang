# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
record_array_source="$assets/RecordArray.pipe"
for profile in debug release; do
    compile_lease "$record_array_source" RecordArray read_record_array "$profile" "$work/record-array-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Wpedantic -Werror -pthread -I "$sdk/include" -I "$assets" \
        "$assets/TemporaryRecordArrayTest.cpp" "$work/record-array-$profile.o" -o "$work/record-array-$profile"
    env -i "$work/record-array-$profile"
    printf 'Checked record arrays and transactional dictionary output passed in %s\n' "$profile"
done

reject_record_array() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/record-array-$label.pipe"
    local log="$work/record-array-$label.log"
    local object="$work/record-array-$label.o"
    sed "$rewrite" "$record_array_source" > "$source"
    if compile_lease "$source" RecordArray read_record_array release "$object" > "$log" 2>&1; then
        printf 'Unexpected acceptance of record array %s\n' "$label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_record_array tag-field 's/when tag == Kind/when key == Kind/' \
    'tagged borrow requires matching leading cint fields'
reject_record_array tag-constant 's/when tag == Kind/when tag == 7/' \
    'tagged borrow requires a declared cint constant'
reject_record_array row-extent 's/\[item.x, item.y\]/[item.x]/' \
    'dictionary row must match its fixed extent'
reject_record_array row-type 's/\[item.x, item.y\]/[true, item.y]/' \
    'dictionary element type mismatch'
reject_record_array key-type 's/result.Add(item.key,/result.Add(true,/' \
    'native dictionary key must have the declared type'
