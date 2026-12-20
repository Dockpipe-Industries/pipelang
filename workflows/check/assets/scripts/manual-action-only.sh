#!/usr/bin/env bash
# The sole allowed edit is the revision on the manual analyzer upload step.
# Compare the raw blobs, including whitespace and the trailing newline.
set -euo pipefail

base=$1
head=$2
path=.github/workflows/ci.yml
temporary=$(mktemp -d)
trap 'rm -rf -- "$temporary"' EXIT
for revision in "$base" "$head"; do
    [[ $(git ls-tree "$revision" -- "$path" | cut -d' ' -f1) == 100644 ]]
    git cat-file blob "$revision:$path" > "$temporary/$revision"
    pattern='^      - uses: github/codeql-action/upload-sarif@[0-9a-f]{40} # v[0-9]+$'
    [[ $(grep -Ec "$pattern" "$temporary/$revision") == 1 ]]
    sed -E 's|^(      - uses: github/codeql-action/upload-sarif@)[0-9a-f]{40}( # v[0-9]+)$|\1PIN\2|' "$temporary/$revision" > "$temporary/$revision.normalized"
done
cmp -s "$temporary/$base.normalized" "$temporary/$head.normalized"
