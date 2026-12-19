# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Sourced by the native.x11 workflow.
owner_source="$assets/UnsignedOwner.pipe"
for profile in debug release; do
    compile_lease "$owner_source" UnsignedOwner exercise_child "$profile" "$work/child-$profile.o"
    "$cxx" -std=c++20 -Wall -Wextra -Werror -UNDEBUG -pthread "$assets/TemporaryUnsignedOwnerTest.cpp" \
        "$work/child-$profile.o" -o "$work/child-$profile"
    env -i "$work/child-$profile"
    printf 'Unsigned resource cleanup passed in %s\n' "$profile"
done

reject_child() {
    local label=$1 rewrite=$2 diagnostic=$3
    local source="$work/child-$label.pipe"
    local log="$work/child-$label.log"
    local object="$work/child-$label.o"
    sed "$rewrite" "$owner_source" > "$source"
    if compile_lease "$source" UnsignedOwner exercise_child release "$object" > "$log" 2>&1; then
        echo "Unexpected acceptance of unsigned resource $label" >&2
        exit 1
    fi
    grep -F "$diagnostic" "$log"
    test ! -e "$object"
}

reject_child parent 's/CloseChild(parent, child)/CloseChild(other, child)/' 'match the parent owners'
reject_child success 's/succeeds != 0/succeeds == 0/' 'requires succeeds != 0'
reject_child escape 's/outcome = InspectChild(parent, child);/cuint leaked = child;/' 'exact scalar type'
reject_child mutation 's/outcome = InspectChild(parent, child);/child = child;/' 'writable scalar storage'
