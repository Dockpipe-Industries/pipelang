#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
scripts=$PWD/workflows/disk/assets/scripts
profile=${PIPELANG_DISK_PROFILE:?Choose native, package, headless or byte-stream}
root=${PIPELANG_DISK_ROOT:?Select a fresh absolute directory outside the checkout}
scenario=${PIPELANG_DISK_SCENARIO:-series}
[[ $(uname -s) == Linux && $root == /* && $(realpath -m -- "$root") == "$root" ]]
[[ $root != "$PWD" && $root != "$PWD/"* ]]
[[ $scenario == series || $scenario == interrupted ]]
umask 077
mkdir -- "$root"
exec 9< "$root"
flock -n 9
mkdir "$root/temp" "$root/cache"
export TMPDIR="$root/temp" XDG_CACHE_HOME="$root/cache"
unset PIPELANG_NATIVE_BUILD_DIRECTORY PIPELANG_NATIVE_BOOTSTRAP_DIRECTORY
export PIPELANG_DISK_SCRATCH="$root"
case "$profile" in
    native)
        export PIPELANG_NATIVE_TOOLCHAIN_PROOF="$root/proof"
        command=("$DOCKPIPE_BIN" --workflow-file workflows/build/config.yml)
        ;;
    package)
        : "${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the native toolchain proof}"
        export PIPELANG_NATIVE_PACKAGE_PROOF="$root/proof"
        command=("$DOCKPIPE_BIN" --workflow-file workflows/release/config.yml)
        ;;
    headless|byte-stream)
        mkdir "$root/proof"
        command=(bash "$scripts/consumer.sh" "$root" "$profile")
        ;;
    *) echo "Unknown profile" >&2; exit 2 ;;
esac
if [[ $profile != native ]]; then
    manifest=${PIPELANG_NATIVE_TOOLCHAIN_PROOF:?Select the installed SDK proof}/sdk/share/pipelang-model/sdk-manifest.json
    sha256sum "$manifest" > "$root/sdk.sha256"
fi

snapshot() {
    (
        cd "$root"
        for directory in proof proof-bootstrap temp cache; do
            if [[ -d $directory ]]; then
                find "$directory" -ignore_readdir_race -printf '%D:%i %b %p\0'
            fi
        done
    ) | awk -f "$scripts/inventory.awk"
}

# The child owns a separate process group. Forward a stop to the whole
# workflow and reap its leader before returning. Never seal a cancelled run.
cancel_measurement() {
    local result=$1
    trap '' INT TERM HUP
    if [[ -n $worker ]]; then
        kill -TERM -- "-$worker" 2>/dev/null || kill -TERM "$worker" 2>/dev/null || true
        wait "$worker" || true
    fi
    echo "Measurement cancelled. Confirm all contained units stopped before discarding $root." >&2
    exit "$result"
}

measure() {
    local phase=$1 status=0 samples=0 peak=0 current largest revision
    local worker=''
    shift
    revision=$(git rev-parse HEAD)
    echo "profile=$profile scenario=$phase run=$root revision=$revision host=$(uname -m)" | tee -a "$root/identity"
    trap 'cancel_measurement 130' INT
    trap 'cancel_measurement 143' TERM
    trap 'cancel_measurement 129' HUP
    setsid "$@" &
    worker=$!
    while kill -0 "$worker" 2>/dev/null; do
        if ! current=$(snapshot); then
            echo "Disk sampling failed during $profile $phase" >&2
            cancel_measurement 2
        fi
        samples=$((samples + 1))
        if (( ${current%% *} > peak )); then
            peak=${current%% *}
            largest=$current
            if ! echo "partial $profile $phase $largest" > "$root/pending" ||
                ! mv -T "$root/pending" "$root/partial"; then
                echo "Could not publish the in-flight measurement for $profile $phase" >&2
                cancel_measurement 2
            fi
        fi
        sleep 0.2
    done
    wait "$worker" || status=$?
    worker=''
    trap - INT TERM HUP
    current=$(snapshot)
    if (( ${current%% *} >= peak )); then
        largest=$current
    fi
    {
        echo "peak $profile $phase $largest samples=$((samples + 1)) exit=$status"
        echo "retained $profile $phase $current exit=$status"
    } | tee -a "$root/measurements"
    if (( status != 0 )); then
        if [[ $phase == interrupted && -f $root/proof/interrupted.marker ]]; then
            if interrupted_job_stopped; then
                seal || echo 'Could not record ownership of the interrupted build' >&2
            else
                echo 'Containment teardown unconfirmed. Cleanup disabled.' >&2
            fi
        fi
        return "$status"
    fi
}

# shellcheck source=workflows/disk/assets/scripts/ownership.sh
source "$scripts/ownership.sh"
if [[ $profile == native || $profile == package ]]; then
    [[ $scenario == series ]]
    measure clean "${command[@]}"
elif [[ $scenario == interrupted ]]; then
    measure interrupted "${command[@]}" interrupted
else
    for phase in clean repeat repeat2 switch return; do
        measure "$phase" "${command[@]}" "$phase"
    done
fi

if [[ $profile == native && ${PIPELANG_BUILD_LINUX_SHARED_RUNTIME:-OFF} == ON ]]; then
    echo 'Shared runtime uses library symlinks. Measurement complete without cleanup authorization.'
elif [[ $profile != package ]]; then
    seal
fi

if [[ ${PIPELANG_DISK_CHECK:-off} == on ]]; then
    [[ $(uname -m) == x86_64 && ${PIPELANG_BUILD_LINUX_SHARED_RUNTIME:-OFF} == OFF ]]
    awk -v profile="$profile" -f "$scripts/check.awk" "$scripts/limits.tsv" "$root/measurements"
fi
