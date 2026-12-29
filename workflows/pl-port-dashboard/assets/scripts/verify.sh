#!/usr/bin/env bash
set -euo pipefail

cd "$1"
for file in archive.sha256 expected.json impact.json indices rejected.txt; do
    test -f "$file" && test ! -L "$file" || exit 1
done

# Only accept simple file names in the checksum manifest.
awk 'NF != 2 || length($1) != 64 || $1 !~ /^[0-9a-f]+$/ ||
     $2 !~ /^[A-Za-z0-9][A-Za-z0-9_.-]*$/ || seen[$2]++ {exit 1}
     END {if (!seen["impact.json"] || NR < 2) exit 1}' archive.sha256
while read -r digest file; do
    test -f "$file"
    test ! -L "$file"
done <archive.sha256
sha256sum --check --strict --quiet archive.sha256
cmp expected.json impact.json
checks=$(wc -l <rejected.txt)
test "$checks" -gt 0
seq 1 "$checks" | cmp - indices

jq -se '
    if length != 1 then error("Expected one matrix document") else .[0] end |
    if (.targets | type) != "array" or (.operations | type) != "array"
    then error("Expected target and operation arrays") else . end |
    [.targets[].target.id] as $ids |
    all(.targets[].target; (.id|type=="string") and (.profile|type=="string") and (.owner|type=="string")) and
    ($ids | length)==35 and ($ids | unique | length)==35 and
    (.operations | length)==1158 and
    ([.operations[] | [.target,.operation]] | unique | length)==1158 and
    ([.operations[].target] | unique)==($ids | sort) and
    ([.operations[] | select(.operation | startswith("desktop-story-"))] |
        length==371 and all(group_by(.operation)[]; length==7)) and
    (.sourceRevision | type=="string") and (.promotion | type=="boolean") and
    all(.operations[];
        (.open | type=="boolean") and (.candidate | type=="array") and (.earlier | type=="array") and
        (.status | IN("partial","untested on this candidate","failed in simulation",
            "physical evidence required","test host requires JavaScript","passed","blocked")))
' impact.json >/dev/null
