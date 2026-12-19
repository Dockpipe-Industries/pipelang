# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced from the contained native.x11 workflow.
fixed_source="$assets/FixedFields.pipe"
for profile in debug release; do
    compile_lease "$fixed_source" FixedFields read_fixed_field "$profile" "$work/fields-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -pthread "$assets/TemporaryFixedFieldsTest.cpp" \
        "$work/fields-$profile.o" -o "$work/fields-$profile"
    env -i "$work/fields-$profile"
    printf 'Checked array fields passed in %s\n' "$profile"
done

reject_field() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/field-$label.pipe"
    local log="$work/field-$label.log"
    local object="$work/field-$label.o"
    sed "$rewrite" "$fixed_source" > "$source"
    if compile_lease "$source" FixedFields read_fixed_field release "$object" > "$log" 2>&1; then
        echo "Unexpected acceptance of array field $label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

layout_error='C layout mismatch for XClientMessageEvent.words'
reject_field length 's/words\[5\]/words[4]/' "$layout_error"
reject_field offset 's/= 56;/= 48;/' "$layout_error"
reject_field element 's/data.l =/data.s =/' "$layout_error"
reject_field empty 's/words\[5\]/words[0]/' 'positive length'
reject_field pointer 's/clong words/Ptr<XClientMessageEvent> words/' 'scalar elements'
reject_field conversion 's/toCULong(event.words.At(index))/toCULong(index)/' 'requires a signed C long'
