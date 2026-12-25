#!/usr/bin/env bash
# Exercise both shard layouts without compiling synthetic fixtures.
set -euo pipefail
scripts=workflows/test/assets/scripts
proof=$(mktemp -d)
trap 'rm -rf -- "$proof"' EXIT
inventory="$scripts/portable-fixtures.txt"
receipt="$proof/executed-fixtures.txt"

verify() {
    cmake "-DSHARD=$1" "-DPROOF=$proof" -P "$scripts/verify-portable-fixtures.cmake"
}

expect_failure() {
    if verify "$1" > "$proof/negative.log" 2>&1; then
        echo "Invalid fixture receipt accepted for $1" >&2
        exit 1
    fi
    grep -Fq "$2" "$proof/negative.log"
}

mkdir "$proof/sanitizer-controls"
coverage="$proof/sanitizer-controls/coverage.txt"
echo 'UBSan signed overflow and array bounds, ASan heap bounds' > "$coverage"
awk '$1 == "language" {print $2}' "$inventory" > "$receipt"
expect_failure language 'Unexpected diagnostic coverage'
echo "empty" > "$proof/sanitizer-controls/race.txt"
echo 'UBSan signed overflow and array bounds, ASan heap bounds, LSan leak' > "$coverage"
expect_failure language "Missing race control evidence"
echo "TSan seeded race and clean context publication" > "$proof/sanitizer-controls/race.txt"
for shard in language extended injection projects compiler-models compiler-flow compiler-async libraries-core libraries-json; do
    awk -v shard="$shard" '$1 == shard {print $2}' "$inventory" > "$receipt"
    verify "$shard"
done
awk '$1 ~ /^compiler-/ {print $2}' "$inventory" > "$receipt"
verify compiler
awk '$1 ~ /^libraries-/ {print $2}' "$inventory" > "$receipt"
verify libraries-runtime
cut -d' ' -f2 "$inventory" > "$receipt"
verify all
expect_failure unknown 'unknown portable fixture shard'
echo semantics >> "$receipt"
expect_failure all 'duplicate fixture'
awk '$2 != "semantics" {print $2}' "$inventory" > "$receipt"
expect_failure all 'missed required fixtures: semantics'

# A shard move keeps the ID. Deleting it from both runners and the shared
# inventory must still fail against the base tree.
guard="$PWD/workflows/check/assets/scripts/preserve-portable-fixtures.sh"
(
    mkdir -p "$proof/checkout/$scripts"
    cp "$inventory" "$proof/checkout/$inventory"
    cd "$proof/checkout"
    git init -q
    empty=$(git write-tree)
    bash "$guard" "$empty"
    git add "$inventory"
    base=$(git write-tree)
    bash "$guard" "$base"
    sed -i 's/^language semantics$/extended semantics/' "$inventory"
    mkdir docs
    cat >docs/portability.md <<'REGISTER'
| Story | Operation | L1 | L2 | M1 | M2 | W1 | W2 |
| [#1] | Fixture | Path | Opt | Due | Gap | Path | Path |
REGISTER
    git add docs/portability.md
    base=$(git write-tree)
    bash "$guard" "$base"
    sed -i 's/Due/Path/;s/Gap/Opt/' docs/portability.md
    bash "$guard" "$base"
    for mutation in 's/Path/Opt/' 's/Opt/Due/' 's/Path/Gap/' 's/Path |$/Due |/' '/Fixture/d' 's/W2/W3/'; do
        git show "$base:docs/portability.md" | sed "$mutation" >docs/portability.md
        if bash "$guard" "$base" > "$proof/regression.log"; then
            echo "Accepted portability regression $mutation" >&2
            exit 1
        fi
        grep -Fq '::error::' "$proof/regression.log"
    done
    git show "$base:docs/portability.md" >docs/portability.md
    bash "$guard" "$base"
    sed -i '/ semantics$/d' "$inventory"
    if bash "$guard" "$base" > "$proof/missing.log"; then
        echo 'Accepted a missing base fixture' >&2
        exit 1
    fi
    grep -Fq 'Removed portable fixture semantics' "$proof/missing.log"
)
