#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
# Ask the target backend for byte sizes, alignments and field offsets using
# the exact types passed to llc, including the nested SharedSemantics values.
set -euo pipefail
export LC_ALL=C

llc=$1
source_ir=$2
output=$3
mkdir "$output"
grep -E '^(target (triple|datalayout) = |%pipe\..* = type )' "$source_ir" > "$output/layout.ll"
grep -E '^@\.pipe\.owned\.(fields\.)?[0-9]+ = ' "$source_ir" > "$output/shapes.ll"
cd "$output"
triple=$(jq -er '.runtime.triple' ../target.json)
grep -Fx "target triple = \"$triple\"" layout.ll

# One exported constant per measurement. Prefixing the type with one
# byte makes the second member start at the natural ABI alignment.
measure() {
    local name=$1 expected=$2 expression=$3
    printf '@proof_%s = constant i64 ptrtoint (ptr getelementptr (%s) to i64)\n' "$name" "$expression" >> layout.ll
    printf '%s %s\n' "$name" "$expected" >> expected.txt
}

layout() {
    local type="%pipe.$1" size=$2
    local name=${1//./_}
    local index=0 offset
    shift 2
    measure "${name}_size" "$size" "$type, ptr null, i32 1"
    measure "${name}_align" 8 "{ i8, $type }, ptr null, i32 0, i32 1"
    for offset in "$@"; do
        measure "${name}_$index" "$offset" "$type, ptr null, i32 0, i32 $index"
        index=$((index + 1))
    done
}

layout text 16 0 8
layout bytes 24 0 8 16
layout owned 56 0 8 16 24 32 40 48
layout owned.field 24 0 8 16
layout argument 16 0 8
layout host.argument 16 0 8
layout step 568 0 8 16 24 32 40 552 560
layout async 48 0 8 16 24 32 40
layout value.0 32 0 8 24
layout value.1 40 0 8 16 24
layout value.2 48 0 8
layout value.3 16 0 8

"$llc" -filetype=asm layout.ll -o layout.s
awk '
    /^_?proof_[[:alnum:]_]+:/ {
        name = $1
        sub(/^_?proof_/, "", name)
        sub(/:$/, "", name)
    }
    name && ($1 == ".quad" || $1 == ".xword") {
        sub(/^0[+]/, "", $2)
        print name, $2
        name = ""
    }
' layout.s > actual.txt
diff -u expected.txt actual.txt

# OwnedShape records words, while the backend reports bytes. A list
# describes its element at word zero, not the two fields of ListView.
awk '
    NR == FNR {
        bytes[$1] = $2
        next
    }
    /^@\.pipe\.owned\.fields\./ {
        split($1, path, ".")
        id = path[5]
        count = split($0, fields, /%pipe\.owned\.field [{]i64 /) - 1
        for (i = 0; i < count; i++) {
            split(fields[i + 2], field, /, ptr @\.pipe\.owned\./)
            split(field[2], reference, ",")
            key = "value_" id "_" i
            if (!(key in bytes) || field[1] !~ /^[0-9]+$/ || field[1] * 8 != bytes[key]) {
                print "Owned field offset mismatch", key > "/dev/stderr"
                exit 1
            }
            print id, i, reference[1]
        }
        next
    }
    /^@\.pipe\.owned\.[0-9]+ / {
        split($1, path, ".")
        id = path[4]
        split($0, parts, /[{]i64 |, i64 |, ptr /)
        key = "value_" id "_size"
        if (!(key in bytes) || parts[3] !~ /^[0-9]+$/ || parts[3] * 8 != bytes[key]) {
            print "Owned shape size mismatch", key > "/dev/stderr"
            exit 1
        }
        print id, "kind", parts[2], "fields", parts[4], parts[5]
    }
' actual.txt shapes.ll > shapes.txt
diff -u - shapes.txt <<'EOF'
0 0 int
0 1 text
0 2 int
0 kind 5 fields 3 @.pipe.owned.fields.0
1 0 uint32
1 1 int
1 2 bool
1 3 text
1 kind 4 fields 4 @.pipe.owned.fields.1
2 0 bool
2 1 1
2 kind 8 fields 2 @.pipe.owned.fields.2
3 0 1
3 kind 6 fields 1 @.pipe.owned.fields.3
EOF
