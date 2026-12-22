#!/bin/bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail

app=$1
pid=
port=0
trap 'if [[ -n $pid ]]; then kill -KILL "$pid" 2>/dev/null || true; fi' EXIT

start_listener() {
    local requested=$port
    : > events
    "$app" --port "$requested" > events 2> diagnostic &
    pid=$!
    timeout 5 bash -c 'until grep -Eq "^[0-9]+$" events; do sleep 0.02; done' || {
        cat diagnostic >&2
        exit 1
    }
    read -r port < events
    [[ $port -gt 0 && ($requested == 0 || $requested == "$port") ]]
}

finish_listener() {
    local expected=$1
    timeout 5 tail --pid="$pid" -s 0.02 -f /dev/null
    wait "$pid"
    pid=
    test ! -s diagnostic
    printf '%s\n%s\n' "$port" "$expected" | cmp - events
}

for signal in INT TERM; do
    start_listener
    # An active listener must still exclude a second bind.
    if timeout 5 "$app" --port "$port" > duplicate.out 2> duplicate.err; then
        exit 1
    fi
    test ! -s duplicate.out
    grep -Fxq 'cannot listen' duplicate.err
    kill -s "$signal" "$pid"
    finish_listener closed

    # Rebind immediately. Keep the peer silent until the server closes it.
    start_listener
    exec 8<>"/dev/tcp/127.0.0.1/$port"
    timeout 5 bash -c 'until grep -Fxq reading events; do sleep 0.02; done'
    sleep 0.05
    kill -s "$signal" "$pid"
    kill -TERM "$pid" 2>/dev/null || true
    kill -INT "$pid" 2>/dev/null || true
    finish_listener $'reading\nclosed'
    exec 8>&-

    # Race shutdown against the first accept after readiness.
    start_listener
    kill -s "$signal" "$pid"
    finish_listener closed
done
