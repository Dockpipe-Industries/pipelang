#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
parent=${PIPELANG_DISK_ROOT:?Select a fresh qualification directory}
[[ $parent == /* && $(realpath -m "$parent") == "$parent" && $parent != "$PWD/"* ]]
umask 077
mkdir -- "$parent"
scripts=$PWD/workflows/disk/assets/scripts
export PIPELANG_DISK_CHECK=on

cleanup() {
    PIPELANG_DISK_CLEANUP=$1 "$DOCKPIPE_BIN" --workflow-file workflows/disk/cleanup.yml
}

expect_refusal() {
    if cleanup apply > "$root/refusal.log" 2>&1; then
        echo "Cleanup did not refuse $1" >&2
        exit 1
    fi
}

# Record both budget verdicts before any cleanup can change the evidence.
for profile in headless byte-stream; do
    PIPELANG_DISK_PROFILE=$profile PIPELANG_DISK_ROOT="$parent/$profile-series" \
        PIPELANG_DISK_SCENARIO=series "$DOCKPIPE_BIN" --workflow-file workflows/disk/config.yml
done

for profile in headless byte-stream; do
    for scenario in series interrupted; do
        root=$parent/$profile-$scenario
        export PIPELANG_DISK_PROFILE=$profile PIPELANG_DISK_ROOT=$root PIPELANG_DISK_SCENARIO=$scenario
        if [[ $scenario == interrupted ]]; then
            status=0
            "$DOCKPIPE_BIN" --workflow-file workflows/disk/config.yml || status=$?
            [[ $status != 0 && -f $root/proof/interrupted.marker ]]
            grep -q 'Error 124' "$root/proof/units/interrupted-compile.output"
        fi

        build=$root/proof/build
        printf 'retained\n' > "$root/debug.dbg"
        printf 'release\n' > "$root/release.tar"
        sha256sum "$root/debug.dbg" "$root/release.tar" "$root/measurements" \
            "$root/source/"* "$root/proof/units/"*.json > "$root/preserved"
        (
            flock -n 9
            expect_refusal 'active root'
        ) 9< "$root"
        touch "$root/retain"
        cleanup apply | grep 'eligible_bytes=0$'
        mv "$root/retain" "$root/retain.checked"
        printf 'user data\n' > "$build/untracked"
        expect_refusal 'new file'
        mv "$build/untracked" "$root/user.data"
        ln -s "$root/user.data" "$build/redirect"
        expect_refusal 'redirect'
        mv "$build/redirect" "$root/redirect.checked"
        grep -qx 'user data' "$root/user.data"

        before=$(du -s -B1 "$build" | cut -f1)
        cleanup preview > "$root/preview.log"
        estimate=$(sed -n 's/^mode=preview .*eligible_bytes=//p' "$root/preview.log")
        [[ $estimate =~ ^[1-9][0-9]*$ && $(du -s -B1 "$build" | cut -f1) == "$before" ]]
        cleanup apply > "$root/apply.log"
        after=$(du -s -B1 "$build" | cut -f1)
        [[ $((before - after)) == "$estimate" ]]
        cleanup apply | grep 'eligible_bytes=0$'
        sha256sum --check --quiet "$root/preserved"
        bash "$scripts/consumer.sh" "$root" "$profile" rebuild
        echo "$profile $scenario estimated=$estimate reclaimed=$((before - after)) rebuild=passed" | tee "$root/cleanup-result"
    done
done
