#!/usr/bin/env bash
set -euo pipefail
scripts=$PWD/workflows/disk/assets/scripts

check_sample() {
    awk -v profile=native -f "$scripts/check.awk" "$scripts/limits.tsv" - <<ROWS
peak native clean $1 objects=$1 exit=0
retained native clean $2 objects=$2 exit=0
ROWS
}

read -r peak retained < <(awk '$1 == "native" {print $2, $3}' "$scripts/limits.tsv")
check_sample "$peak" "$retained"
for metric in peak retained; do
    candidate_peak=$peak
    candidate_retained=$retained
    if [[ $metric == peak ]]; then
        candidate_peak=$((peak + 1))
    else
        candidate_retained=$((retained + 1))
    fi
    if diagnostic=$(check_sample "$candidate_peak" "$candidate_retained" 2>&1); then
        echo "Missed $metric breach" >&2
        exit 1
    fi
    [[ $diagnostic == *"native: clean $metric observed="* && $diagnostic == *"objects="* ]]
done

for row in 'peak native clean 1 exit=0' 'peak native clean 1 exit=1'; do
    if awk -v profile=native -f "$scripts/check.awk" "$scripts/limits.tsv" - <<< "$row" 2>/dev/null; then
        echo "Accepted an incomplete or unsuccessful measurement" >&2
        exit 1
    fi
done
