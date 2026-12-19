# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
dictionary_source="$assets/DictionaryInput.pipe"
for profile in debug release; do
    compile_lease "$dictionary_source" DictionaryInput read_dictionary "$profile" "$work/dictionary-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -pthread -I "$sdk/include" \
        "$assets/TemporaryDictionaryTest.cpp" "$work/dictionary-$profile.o" -o "$work/dictionary-$profile"
    env -i "$work/dictionary-$profile"
    printf 'Read-only dictionary input passed in %s\n' "$profile"
done

reject_dictionary() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/dictionary-$label.pipe"
    local log="$work/dictionary-$label.log"
    local object="$work/dictionary-$label.o"
    sed "$rewrite" "$dictionary_source" > "$source"
    if compile_lease "$source" DictionaryInput read_dictionary release "$object" > "$log" 2>&1; then
        echo "Unexpected acceptance of dictionary $label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_dictionary key 's/Dictionary<cint, cint>/Dictionary<cuint, cint>/' 'dictionary key must have the declared type'
reject_dictionary pointer 's/FixedArray<cshort, 3>/FixedArray<Ptr<cint>, 3>/' 'unsupported C entry parameter'
reject_dictionary empty 's/FixedArray<cshort, 3>/FixedArray<cshort, 0>/' 'unsupported C entry parameter'
reject_dictionary escape 's/return toInt(values.At(column));/return rows.At(selected);/' 'cannot escape'
reject_dictionary mutation 's/cint selected = key;/cint selected = key; aliases = aliases;/' 'writable scalar storage'
reject_dictionary mismatch 's/View<cshort>/View<cint>/' 'must match the dictionary'
