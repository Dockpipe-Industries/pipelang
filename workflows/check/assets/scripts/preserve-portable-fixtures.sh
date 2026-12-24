#!/usr/bin/env bash
# Removing both a test and its expectation must not turn a regression green.
set -euo pipefail
base=${1:?select the PR base commit}
inventory=workflows/test/assets/scripts/portable-fixtures.txt
git cat-file -e "$base^{tree}"
tracked=$(git ls-tree --name-only "$base" -- "$inventory")
if [[ -z "$tracked" ]]; then
    # The first PR introducing the inventory has no earlier list.
    test -s "$inventory"
    exit 0
fi
previous=$(mktemp)
trap 'rm -f -- "$previous"' EXIT
git show "$base:$inventory" > "$previous"
awk '
    NR == FNR {
        expected[$2] = 1
        next
    }
    { delete expected[$2] }
    END {
        for (fixture in expected) {
            print "::error::Removed portable fixture " fixture
            missing = 1
        }
        exit missing
    }
' "$previous" "$inventory"

# A status is a declared floor for each operation and target. Native execution
# remains a separate requirement. This also covers documentation-only changes.
register=docs/portability.md
if [[ -n "$(git ls-tree --name-only "$base" -- "$register")" ]]; then
    git show "$base:$register" > "$previous"
    awk -F ' *[|] *' '
        BEGIN {
            rank["Gap"] = 1
            rank["Due"] = 1
            rank["Opt"] = 3
            rank["Path"] = 4
        }
        /^\| Story / && NR == FNR {
            header = $0
            for (column = 4; column <= 9; column++)
                target[column] = $column
        }
        /^\| Story / && NR != FNR && $0 == header { matched++ }
        /^\| \[#/ {
            if (NR == FNR) {
                for (column = 4; column <= 9; column++)
                    baseline[$2, column] = $column
                next
            }
            for (column = 4; column <= 9; column++)
                current[$2, column] = $column
        }
        END {
            if (matched != 1) {
                print "::error::Changed portability target columns"
                exit 1
            }
            for (key in baseline) {
                if (rank[current[key]] < rank[baseline[key]]) {
                    split(key, parts, SUBSEP)
                    printf "::error::Reduced portability for %s on %s from %s to %s\n", parts[1], target[parts[2]], baseline[key], current[key]
                    failed = 1
                }
            }
            exit failed
        }
    ' "$previous" "$register"
fi
