#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

# Read inclusive instruction costs at the authored call sites. Require
# source locations as well as symbols so a stripped binary cannot pass.
grep -Eq "^f[li]=.*Entry[.]pipe$" cpu.out
awk '
    /^cfi=/ { source = $0 }
    /^cfn=NativeProfile.Work.(Compute|Allocate)$/ && source ~ /Work[.]pipe$/ {
        method = $0
        if (getline <= 0 || $1 != "calls=1") exit 1
        if (getline <= 0 || $1 !~ /^[0-9]+$/ || $2 !~ /^[0-9]+$/) exit 1
        if (method == "cfn=NativeProfile.Work.Compute") compute += $2
        else allocate += $2
    }
    END {
        if (allocate <= 0 || compute <= allocate) exit 1
        print "Compute instructions", compute, "Allocate instructions", allocate
    }
' cpu.out > attribution.txt

jq -er '
    .ftbl as $frames |
    [.pps[] | select(any(.fs[]; $frames[.] | contains("NativeProfile.Work.Allocate (Work.pipe:15)")))] |
    (map(.tb) | add) as $bytes |
    select($bytes > 0) | "Allocate heap bytes \($bytes)"
' heap.dhat >> attribution.txt
jq -es '
    if length != 3 or any(.[]; .outcome != "completed" or .elapsed_s <= 0 or .aggregate_peak_bytes <= 0)
    then error("Missing profiling measurements") else . end |
    .[0].elapsed_s as $baseline |
    map({elapsed_s, aggregate_peak_bytes, relative_wall_time: (.elapsed_s / $baseline)}) |
    {baseline: .[0], callgrind: .[1], dhat: .[2]}
' baseline.json cpu.json heap.json > overhead.json
cat target.txt attribution.txt overhead.json
