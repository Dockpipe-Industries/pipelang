#!/usr/bin/env bash
set -euo pipefail

snapshot=$1
root=$(realpath -e "$2")
mkdir "$snapshot/receipts"
jq -r '.operations[] | (.candidate,.earlier,.reviewEvidence) | .. | objects |
    .record?,.detail?,.releaseRecord?,.control?,.results?,.verification? |
    strings | select(test("^pl-[a-zA-Z0-9._-]+/[a-zA-Z0-9._/ -]+$") and (contains("\n") | not))' \
    "$snapshot/impact.json" | LC_ALL=C sort -u |
while IFS= read -r path; do
    [[ "$path" != *..* && "${path,,}" != *private* ]] || continue
    source="$root/$path"
    [[ -f "$source" && "$(realpath "$source")" == "$source" ]] || continue
    install -D -m 600 "$source" "$snapshot/receipts/$path"
    echo "$path"
done | jq -Rn '[inputs]' >"$snapshot/links.json"
