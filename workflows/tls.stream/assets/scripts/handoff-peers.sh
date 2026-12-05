#!/usr/bin/env bash
# Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
set -euo pipefail
application=$1
credentials=$2
cd "$credentials"
printf %s "${3:-exact}" > mode

server=''
cleanup() {
    if [[ -n "$server" ]]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
}
trap cleanup EXIT

: > server.stdout
"$application" 0 > server.stdout 2> server.stderr &
server=$!
port=''
until [[ "$port" =~ ^[1-9][0-9]{0,4}$ ]]; do
    if ! kill -0 "$server" 2>/dev/null; then
        cat server.stderr >&2
        exit 1
    fi
    read -r port < server.stdout || true
    sleep 0.02
done
test "$port" -le 65535
if [[ "${3:-exact}" == cancel || "${3:-exact}" == cancel-upgrade || "${3:-exact}" == cancel-reply || "${3:-exact}" == late-progress ]]; then
    output=$("$application" "$port" --cancel-body-after-ms=1500)
else
    output=$("$application" "$port")
fi
test "$output" = 0
wait "$server"
server=''
test "$(tail -n 1 server.stdout)" = 0
printf '%s\n' 'Source-authored peers completed the bounded hybrid TLS transfer'
