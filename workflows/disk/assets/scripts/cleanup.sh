#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
root=${PIPELANG_DISK_ROOT:?Select an existing private measurement root}
mode=${PIPELANG_DISK_CLEANUP:-preview}
[[ $mode == preview || $mode == apply ]]
[[ $root == /* && $root != / && $root != "$PWD" && $root != "$PWD/"* ]]
[[ $(realpath -e -- "$root") == "$root" && -O $root && $(stat -c %a "$root") == 700 ]]
exec 9< "$root"
if ! flock -n 9; then
    echo 'Run is active' >&2
    exit 1
fi
[[ -f $root/ownership && ! -L $root/ownership && -O $root/ownership ]]
mapfile -t receipt < "$root/ownership"
profile=${receipt[0]}
[[ $profile == headless || $profile == byte-stream || $profile == native ]]
# shellcheck source=workflows/disk/assets/scripts/ownership.sh
source workflows/disk/assets/scripts/ownership.sh
actual=$(fingerprint)
if [[ $actual != "${receipt[1]}" ]]; then
    echo 'Build inventory changed. Preserving all files.' >&2
    exit 1
fi
if [[ -e $root/retain || -L $root/retain ]]; then
    echo 'Retained by owner. eligible_bytes=0'
    exit 0
fi

allocated() {
    du -s -B1 -- "$root/proof/build" | cut -f1
}

eligible -printf 'blocks_512=%b %p\n'
estimate=$(eligible -printf '%b\n' | awk '{blocks += $1} END {printf "%.0f", blocks * 512}')
echo "mode=$mode profile=$profile eligible_bytes=$estimate"
if [[ $mode == apply && $estimate != 0 ]]; then
    before=$(allocated)
    eligible -delete
    after=$(allocated)
    echo "reclaimed_bytes=$((before - after))"
    seal
fi
