# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the contained native.x11 workflow.
scalar_source="$assets/ScalarReferences.pipe"
for profile in debug release; do
    compile_lease "$scalar_source" ScalarReferences advance_scalars "$profile" "$work/references-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -pthread \
        "$assets/TemporaryScalarReferencesTest.cpp" "$work/references-$profile.o" -o "$work/references-$profile"
    env -i "$work/references-$profile"
    printf 'Mutable native scalar references passed in %s\n' "$profile"
done

reject_reference() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/reference-$label.pipe"
    local log="$work/reference-$label.log"
    local object="$work/reference-$label.o"
    sed "$rewrite" "$scalar_source" > "$source"
    if compile_lease "$source" ScalarReferences advance_scalars release "$object" > "$log" 2>&1; then
        echo "Unexpected acceptance of scalar reference $label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_reference alias 's/addressOf(previous)/addressOf(current)/' 'distinct input records'
reject_reference literal 's/addressOf(previous)/addressOf(0)/' 'scalar local'
reject_reference parameter 's/addressOf(previous)/addressOf(input)/' 'scalar local'
reject_reference escape 's/return current;/return addressOf(current);/' 'cannot escape'
reject_reference entry 's/Run(cint input)/Run(Ref<cint> input)/' 'unsupported C entry parameter'
