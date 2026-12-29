#!/usr/bin/env bash
set -euo pipefail
umask 077

scripts=$(realpath "$(dirname "$0")")
base="$PWD/bin/pl-port"
name=$(cat "$base/current")
[[ $name =~ ^report\.[A-Za-z0-9]+$ ]]
snapshot="$base/snapshots/$name"
test -d "$snapshot"
bash "$scripts/verify.sh" "$snapshot"
cmp "$snapshot/impact.json" "$base/impact.json"
work=$(mktemp -d "$base/test.XXXXXXXX")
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
echo 0 >>"$work/input/indices"
reject invalid-sequence
cp "$snapshot/indices" "$work/input/"
echo ' ' >>"$work/input/impact.json"
reject checksum-mismatch
jq '.operations[0]=.operations[1]' "$snapshot/impact.json" >"$work/input/impact.json"
cp "$work/input/impact.json" "$work/input/expected.json"
(
    cd "$work/input"
    grep -v '  impact.json$' archive.sha256 >changed
    sha256sum impact.json >>changed
    mv changed archive.sha256
)
reject duplicate-operation
echo 'Verified embedded matrix, metadata, rejection sequence, checksum and duplicate controls.'
