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
