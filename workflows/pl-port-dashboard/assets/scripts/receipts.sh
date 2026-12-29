#!/usr/bin/env bash
set -euo pipefail

snapshot=$1
root=$(realpath -e "$2")
readonly max_files=2048
readonly max_file_bytes=$((16 * 1024 * 1024))
readonly max_total_bytes=$((128 * 1024 * 1024))
files=0
total_bytes=0
mkdir "$snapshot/receipts"
jq -r '.operations[] | (.candidate,.earlier,.reviewEvidence) | .. | objects |
    .record?,.detail?,.releaseRecord?,.control?,.results?,.verification? |
    strings | select(test("^pl-[a-zA-Z0-9._-]+/[a-zA-Z0-9._/ -]+$") and (contains("\n") | not))' \
    "$snapshot/impact.json" | LC_ALL=C sort -u |
while IFS= read -r path; do
    [[ "$path" != *..* && "${path,,}" != *private* ]] || continue
    source="$root/$path"
    [[ -f "$source" && "$(realpath "$source")" == "$source" ]] || continue
    bytes=$(stat -c %s -- "$source")
    if (( files >= max_files || bytes > max_file_bytes || bytes > max_total_bytes - total_bytes )); then
        echo "Receipt import limit exceeded at $path" >&2
        exit 1
    fi
    destination="$snapshot/receipts/$path"
    mkdir -p -- "${destination%/*}"
    # Bound the read even if the source grows after stat.
    head -c "$((bytes + 1))" -- "$source" >"$destination"
    [[ $(stat -c %s -- "$destination") == "$bytes" ]] || exit 1
    files=$((files + 1))
    total_bytes=$((total_bytes + bytes))
    echo "$path"
done | jq -Rn '[inputs]' >"$snapshot/links.json"
