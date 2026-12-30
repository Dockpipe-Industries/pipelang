#!/usr/bin/env bash
set -euo pipefail
umask 077

scripts=$(realpath "$(dirname "$0")")
base="$PWD/bin/pl-port"
exec 9>>"$base/.publish.lock"
flock -s 9
name=$(cat "$base/current")
[[ $name =~ ^report\.[A-Za-z0-9]+$ ]]
snapshot="$base/snapshots/$name"
test -d "$snapshot"
bash "$scripts/verify.sh" "$snapshot"
cmp "$snapshot/impact.json" "$base/impact.json"
work=$(mktemp -d "$base/test.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
extract() {
    awk -v id="$1" 'index($0,"id=\"" id "\"") {getline; sub(/<.*/, ""); print; exit}' "$base/index.html" |
        base64 -d
}
extract snapshot | cmp - "$snapshot/impact.json"
extract metadata >"$work/meta.json"
jq -e --arg digest "$(sha256sum <"$snapshot/impact.json" | cut -c1-64)" \
    --arg base "snapshots/${snapshot##*/}/" --argjson checks "$(wc -l <"$snapshot/indices")" \
    --slurpfile links "$snapshot/links.json" '
        .base==$base and .digest==$digest and .checks==$checks and .links==$links[0]
    ' "$work/meta.json" >/dev/null

# Mutate only private copies of the input. A broken import must fail before rendering.
mkdir "$work/input"
cp "$snapshot"/{archive.sha256,impact.json,expected.json,indices,rejected.txt} "$work/input/"
while read -r digest file; do
    if [[ $file != impact.json ]]; then
        cp "$snapshot/$file" "$work/input/"
    fi
done <"$snapshot/archive.sha256"
bash "$scripts/verify.sh" "$work/input"
reject() {
    if bash "$scripts/verify.sh" "$work/input" >"$work/$1.log" 2>&1; then
        echo "Unexpectedly accepted $1" >&2
        exit 1
    fi
}
refresh_manifest() (
    cd "$work/input"
    while read -r digest file; do
        sha256sum -- "$file"
    done <archive.sha256 >changed
    mv changed archive.sha256
    sha256sum --check --strict --quiet archive.sha256
)

# Exercise bundles that pin the expected matrix as well as the actual one.
(
    cd "$work/input"
    if ! grep -Eq '[[:space:]]expected\.json$' archive.sha256; then
        sha256sum expected.json >>archive.sha256
    fi
)
echo 0 >>"$work/input/indices"
refresh_manifest
reject invalid-sequence
cp "$snapshot/indices" "$work/input/"
refresh_manifest
echo ' ' >>"$work/input/impact.json"
reject checksum-mismatch
stage_matrix() (
    cd "$work/input"
    jq "$1" "$snapshot/impact.json" >impact.json
    cp impact.json expected.json
    refresh_manifest
)
stage_matrix '.operations[0]=.operations[1]'
reject duplicate-operation
stage_matrix '., .'
reject multiple-documents
for field in targets operations; do
    stage_matrix ".$field |= (to_entries | map(.key |= tostring) | from_entries)"
    reject "object-$field"
done

# A rejected receipt must leave no snapshot or published report behind.
mkdir -p "$work/evidence/pl-test" "$work/checkout"
truncate -s 16777217 "$work/evidence/pl-test/oversize"
stage_matrix '.operations[0].candidate = [{record:"pl-test/oversize"}]'
(
    cd "$work/checkout"
    export PL_PORT_BUNDLE="$work/input" PL_PORT_EVIDENCE_ROOT="$work/evidence"
    if bash "$scripts/render.sh" >"$work/oversize.log" 2>&1; then
        echo "Unexpectedly accepted oversized receipt" >&2
        exit 1
    fi
    grep -Fq 'Receipt import limit exceeded' "$work/oversize.log"
    test -z "$(find bin/pl-port/snapshots -mindepth 1 -print -quit)"
    test ! -e bin/pl-port/current
)

# Stop on either side of the single publication rename, including migration
# from the original flat layout. Keep the real dashboard read-only.
stage_matrix '.sourceRevision = "publication-test"'
(
    mkdir "$work/checkout/docs"
    cp docs/portability.md "$work/checkout/docs/"
    cd "$work/checkout"
    export PL_PORT_BUNDLE="$work/input"
    unset PL_PORT_WORKERS PL_PORT_EVIDENCE_ROOT
    cp "$base"/{current,index.html,impact.json} bin/pl-port/
    original=$base
    base="$PWD/bin/pl-port"
    mv() {
        if [[ ${!#} == "$base/.published" ]]; then
            if [[ $interrupt == after ]]; then
                command mv "$@" || exit 1
            fi
            exit 77
        fi
        command mv "$@"
    }
    export -f mv
    export base interrupt
    for interrupt in before after; do
        status=0
        bash "$scripts/render.sh" || status=$?
        test "$status" = 77
        extract snapshot | cmp - "$base/impact.json"
        extract metadata | jq -e --arg name "$(cat "$base/current")" \
            '.base == ("snapshots/" + $name + "/")' >/dev/null
        if [[ $interrupt == before ]]; then
            for file in current index.html impact.json; do
                cmp "$original/$file" "$base/$file"
            done
            test -z "$(find "$base/snapshots" -mindepth 1 -print -quit)"
        else
            cmp "$work/input/impact.json" "$base/impact.json"
            cmp "$base/snapshots/$(cat "$base/current")/impact.json" "$base/impact.json"
        fi
    done
)
echo 'Verified embedded report, matrix structure, rejection sequence, checksums, receipt limits and atomic publication.'
