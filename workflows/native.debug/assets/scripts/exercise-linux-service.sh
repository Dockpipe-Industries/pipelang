#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
export LC_ALL=C
proof=${1:?Supply the campaign output directory}
variant=${2:?Supply the Linux variant}
profile=${3:?Supply the build profile}
results=${4:?Supply the directory containing the service}
shift 4
runner=("$@")
cd "$results"
test "$(id -u)" -ne 0
grep -Eq '^CapEff:[[:space:]]+0+$' /proc/self/status
grep -Eq '^NoNewPrivs:[[:space:]]+1$' /proc/self/status
umask 077

assert_result() {
    local name=$1 status=$2 expected=$3 message=$4
    test "$status" = "$expected"
    if [[ $expected == 0 ]]; then
        test ! -s "$results/$name.err"
        printf '%s\n' "$message" | cmp - "$results/$name.out"
    else
        test ! -s "$results/$name.out"
        printf '%s\n' "$message" | cmp - "$results/$name.err"
    fi
    printf '%s %s %s %s %s\n' "$variant" "$profile" "$name" "$status" "$message" | tee -a "$proof/runs.log"
}

refuse_start() {
    local name=$1 generation=$2 message=$3 status=0
    timeout 8 "${runner[@]}" "$results/service" "$generation" \
        > "$results/$name.out" 2> "$results/$name.err" || status=$?
    assert_result "$name" "$status" 1 "$message"
}

exercise_stop() {
    local name=$1 generation=$2 status=0 observed=false
    printf run > ./command
    timeout 8 "${runner[@]}" "$results/service" "$generation" \
        > "$results/$name.out" 2> "$results/$name.err" &
    local child=$!
    for ((poll = 0; poll < 250; poll++)); do
        if [[ -f data/state && $(<data/state) == "ready $generation" ]]; then
            observed=true
            break
        fi
        if ! kill -0 "$child" 2>/dev/null; then
            break
        fi
        sleep 0.01
    done
    if [[ $observed != true ]]; then
        wait "$child" || status=$?
        cat "$results/$name.err" >&2
        echo "Service failed to reach ready, exit $status" >&2
        return 1
    fi
    if [[ $name == denied-stop ]]; then
        chmod 500 data
    fi
    printf stop > next
    mv next command
    wait "$child" || status=$?
    if [[ $name == denied-stop ]]; then
        chmod 700 data
        assert_result "$name" "$status" 1 file.stage_failed
        printf 'ready %s' "$generation" | cmp - data/state
    else
        assert_result "$name" "$status" 0 1
        printf 'stopped %s' "$generation" | cmp - data/state
    fi
}

mkdir clean interrupted
cd clean
mkdir data
refuse_start missing first file.open_failed
test ! -e data/state
printf low > sensor
refuse_start invalid first 'invalid sample'
test ! -e data/state
printf high > sensor
exercise_stop start first
chmod 500 data
refuse_start read-only second file.stage_failed
chmod 700 data
printf 'stopped first' | cmp - data/state
exercise_stop restart second
cd "$results/interrupted"
mkdir data
printf high > sensor
exercise_stop denied-stop first
refuse_start unclean second 'unclean restart'
printf 'ready first' | cmp - data/state
for directory in "$results"/{clean,interrupted}/data; do
    test "$(ls -A "$directory")" = state
done
